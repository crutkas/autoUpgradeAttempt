# Module MSIX packaging

Ship a WinUI module as its own self-contained MSIX inside the PowerToys installer. The installer registers the package on install, updates it on upgrade and repair, and removes it on uninstall.

Command Palette predates this and keeps its own flow (`CmdPal.wxs`, `InstallCmdPalPackageCA`).

## Opt in

1. **Project.** In the module's `.csproj`, set the package name and import the shared targets at the end:

   ```xml
   <PropertyGroup>
     <PowerToysModuleMsixName>Foo</PowerToysModuleMsixName>
   </PropertyGroup>
   <Import Project="$(RepoRoot)src\Common.ModuleMsix.targets" />
   ```

   - Remove any `WindowsPackageType=None` from the project.
   - Build into the module's own folder, e.g. `WinUI3Apps\Foo`, so its files stay out of the `WinUI3Apps` root harvest.
   - Don't set `ProjectPriFileName` on the app; the package needs the default `resources.pri`. Library `.pri` files that code loads by name must still land in the output folder.

2. **Manifest.** Add `Package.appxmanifest`:
   - `Publisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US"`
   - `rescap:Capability Name="runFullTrust"`
   - Any version works; the build stamps the PowerToys version into `Identity/@Version`.
   - The standard logo set. If the project has none, generate it from the module's `.ico`.
   - An execution alias, which the runner launches (step 5). `runas` on the alias elevates the package; no `allowElevation` capability is needed. Dev Config elevates its packaged helper the same way.

     ```xml
     <uap3:Extension Category="windows.appExecutionAlias" Executable="PowerToys.Foo.exe" EntryPoint="Windows.FullTrustApplication">
       <uap3:AppExecutionAlias>
         <desktop:ExecutionAlias Alias="PowerToys.Foo.exe" />
       </uap3:AppExecutionAlias>
     </uap3:Extension>
     ```

   - Use a literal `Executable`. MakeAppx doesn't substitute `$targetnametoken$` there.
   - If the module writes `HKCU` or `%LOCALAPPDATA%`, turn off `desktop6:RegistryWriteVirtualization` and `desktop6:FileSystemWriteVirtualization`, and add `rescap:Capability Name="unvirtualizedResources"`. Otherwise those writes go to a package-private copy.

3. **Installer.** In `installer\PowerToysSetupVNext\ModuleMsix.wxs`, add a `ComponentRef` to the group and this component. Generate a new fixed GUID; auto-GUIDs fail with WIX0230.

   ```xml
   <DirectoryRef Id="ModuleMsixInstallFolder"><Directory Id="ModuleMsixFooFolder" Name="Foo" /></DirectoryRef>
   <DirectoryRef Id="ModuleMsixFooFolder">
     <Component Id="ModuleMsix_Foo" Guid="NEW-FIXED-GUID">
       <RegistryKey Root="$(var.RegistryScope)" Key="Software\Classes\powertoys\components">
         <RegistryValue Type="string" Name="ModuleMsix_Foo" Value="" KeyPath="yes" />
       </RegistryKey>
       <File Id="ModuleMsix_Foo.msix" Source="$(var.BinDir)ModuleMsix\Foo\Foo.msix" />
       <RemoveFolder Id="RemoveModuleMsixFooFolder" On="uninstall" />
     </Component>
   </DirectoryRef>
   ```

4. **Remove the old files.** Delete the module's `.wxs` and its references in `Product.wxs`, `PowerToysInstallerVNext.wixproj` (`Compile` and `.bk` restore), `PowerToysSetupCustomActionsVNext.vcxproj` (`.bk` copy) and `generateAllFileComponents.ps1`. Drop its loose files from `ESRPSigning_core.json` and `verify-installation-script.ps1`.

5. **Launch path.** In the module interface, add two constants and call the shared launcher, `src\common\utils\module_msix_launch.h`:

   ```cpp
   #include <common/utils/module_msix_launch.h>

   const std::wstring ExecutionAlias = L"PowerToys.Foo.exe";
   const std::wstring PackageAumid = L"Microsoft.PowerToys.Foo_8wekyb3d8bbwe!App";

   m_hProcess = module_msix::launch(ExecutionAlias, PackageAumid, args, runAsAdmin);
   ```

   - It `ShellExecuteEx`es `%LOCALAPPDATA%\Microsoft\WindowsApps\<Alias>`, with `runas` when `runAsAdmin` is set. A program outside the package can't run an exe in the package folder by path.
   - It returns the process handle, so tracking and termination on disable keep working.
   - If the alias is missing, it logs a warning and activates the AUMID, which can't elevate.
   - Settings, OOBE, Quick Access, PowerToys Run and Command Palette signal the runner's events, so they take this path too. Example: `EnvironmentVariablesModuleInterface\dllmain.cpp`.

No pipeline or signing changes are needed per module.

## What the shared pieces do

| Piece | Behavior |
|-------|----------|
| `src\Common.ModuleMsix.targets` | Sets MSIX + self-contained WinAppSDK. In CI or with `GeneratePackageLocally=true`, writes `<Platform>\<Config>\ModuleMsix\<Name>\<Name>.msix`. Stamps the 4-part PowerToys version into the manifest. |
| `InstallModuleMsixPackagesCA` | Adds every `INSTALLFOLDER\ModuleMsix\*\*.msix` and force-updates from any version. Per-machine installs also provision the package for all users. |
| `UninstallModuleMsixPackagesCA` | Deprovisions (per-machine) and removes each package by family name. Skipped during upgrade. |
| `job-build-project.yml` | Unpacks each module MSIX, signs its content, verifies it, then repacks. Does nothing when there are no modules. |
| `ESRPSigning_core.json` | Signs `ModuleMsix\*\*.msix` in "Sign Core PowerToys". |

## Install lifecycle

| Action | Per-user | Per-machine |
|--------|----------|-------------|
| Install | Registers for the current user | Registers for the current user and provisions for all users |
| Upgrade | Old product's uninstall CA is skipped; the new package updates in place | Same, and the provisioned version is updated |
| Repair | Re-adds the package | Re-adds the package and re-provisions it |
| Uninstall | Removes the package | Deprovisions it and removes it for all users |

Both CAs run deferred and impersonated, with `Return="ignore"`, so a package failure is logged but doesn't fail setup.

## Build locally

```powershell
msbuild Foo.csproj /p:Platform=x64 /p:Configuration=Release /p:GeneratePackageLocally=true
```

Sideloading the unsigned local package requires signing it with a test certificate that the machine trusts.

## Known limits

- No rollback CA. A failed install after the package is added leaves the package registered.
- A module that is dropped from a later release leaves its package installed; remove it explicitly in that release.
- If the user turns off the module's execution alias, the runner logs a warning and falls back to AUMID activation, which can't run as administrator.
- Version stamping in official (XES) builds hasn't been verified yet.
