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

   Remove any `WindowsPackageType=None` from the project.

2. **Manifest.** Add `Package.appxmanifest`:
   - `Publisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US"`
   - `rescap:Capability Name="runFullTrust"`
   - Any version works; the build stamps the PowerToys version into `Identity/@Version`.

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

4. **Launch path.** Remove the module's files from the `WinUI3Apps` harvest, and launch it by AUMID (`shell:AppsFolder\<PackageFamilyName>!App`) instead of by exe path.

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
- Version stamping in official (XES) builds hasn't been verified yet.
