# Verify the Windows installers (R2)

[Download from Mr-Shakos/SafeHouse](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-slyforge-v1.0.0-windows-r2) · [SHA-256 checksums for this release](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SHA256SUMS.txt)

**Windows may display “Unknown publisher” or report an untrusted certificate.** The SafeHouse and SlyForge Studio setup files have a self-signed Authenticode signature named **Mr-Shakos**. The name is chosen by the project. A public certificate authority has not verified that name. The DigiCert timestamp confirms the signing time only.

Keep Windows security settings in place. You do not need to import a certificate, add a trusted root or turn off SmartScreen to check these downloads. If Windows blocks the installer or the checksum differs, leave it closed.

## Check the download before opening it

1. Download the installer from this repository's release page. Open PowerShell in your download folder.
2. Run the command for your file. Compare the **entire SHA-256 value** with the corresponding value below. Uppercase and lowercase are equivalent.
3. For the signer details, right-click the file and open **Properties → Digital Signatures → Mr-Shakos → Details**. A matching name alone cannot identify a file.

### SlyForge Studio v1.0.0

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\SlyForge-Studio-1.0.0-Setup.exe
```

`A4972EBC9249854B084AA465FAEFAE3921478723AA535C99B0637B48331106BD`

### SafeHouse Launcher 0.4.0 for Windows x64

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\SafeHouse-Launcher-Windows-x86_64-Setup.exe
```

`9864D4CF1361C8F7D80D6D16504793D542335A9C922F5CAD2B4A30E31D5BBF10`

### Certificate fingerprint

Both installers use the same certificate. This SHA-256 fingerprint identifies the public certificate, separately from the file checksums above.

`D88C35F3933DFE1209B534DDD61245C5F30710CF485709FA29C4D2B96C11A047`

## Earlier downloads

The first signed edition used the following hashes. The R2 wizard updates the setup and uninstall screens. Both editions install the same application files.

| First signed edition | Historical SHA-256 |
| --- | --- |
| SlyForge Studio v1.0.0 | `002B8C8A87D1AC2A32352A4B4F644419A24C7A493E99052EBC1BE8790BA52AF6` |
| SafeHouse Launcher 0.4.0 | `19A8420E9C244426551DFE54B6066CEEFDFA9B938089D7409EA389F02CFEFF0C` |

The first Windows installers released on 16 December 2026 were unsigned. The signed installers update the publisher information and use the same application files. R2 updates the download links in the portable and sample archives. The mod packages are unchanged. The new signatures cover the two setup files only.

| Earlier unsigned installer | Historical SHA-256 |
| --- | --- |
| SlyForge Studio v1.0.0 | `6EFB9DADF54A22189EEC2A58A5F01C82FBA70392DD131EFCAE29725F4E2224C7` |
| SafeHouse Launcher 0.4.0 | `281286DDEFA17D9126AF04849A11011FA590C15B4FC2B92BF2BDD5B3DC16C6DC` |

[Microsoft's explanation of SmartScreen warnings](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/smartscreen-reputation) · [Packaging and signing for maintainers](../../docs/PACKAGING.md)
