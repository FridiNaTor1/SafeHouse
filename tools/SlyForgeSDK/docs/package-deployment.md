# Local guest package deployment

These six developer commands run in the Windows SDK. They operate on an explicit
local Mods directory and take effect on the next launch or test. They do not
contact a running game. No guest can call them. Use a separate root outside the
SDK, project and game directories. No compiler is needed for review.

| SlyForge.Cli command | Result |
| --- | --- |
| `package.validate <root> <archive.sly3mod>` | Check the v3 archive, module, assets, permissions and dependencies against this library without installing it. Review `Id`, `Digest`, `Regions`, `Permissions`, `Dependencies` and `Diagnostics`. |
| `package.install <root> <archive.sly3mod> <digest>` | Install the reviewed files. A new or changed package starts disabled. Reinstalling identical content retains any current approval. |
| `package.enable <root> <id> <digest>` | Grant this exact version its declared permissions. Review and enable required packages separately. |
| `package.disable <root> <id>` | Revoke the local grant, even for an unreadable package. Returns `Id` and `Enabled: false`. |
| `package.rollback <root> <id> <current-digest>` | Restore the previous validated snapshot. Review the returned digest and permissions before enabling it again. |
| `package.remove <root> <id> <current-digest>` | Remove the installed v3 package, grant, cover and update snapshots. Disable approved dependents first. Private data, other packages and legacy backups stay in place. |

Use the absolute root containing `Packages`. Run `SlyForge.Cli library list <root>`
to review installed versions. Copy the exact uppercase `Digest` from the review.
It covers the executable content and manifest. The ZIP hash and optional launcher
artwork are separate. Treat the digest as a change check, never as proof of trust.
Only a matching original legacy sample can be replaced. Review its backup and
append `--replace-legacy <ReplacesLegacy.ReviewCode>` to the install command.

Commands finish synchronously. Exit 0 returns one JSON value on stdout. Exit 1
reports a failed operation on stderr and exit 2 reports incorrect syntax.
Validation, installation, enabling and rollback return package details. Check
`Diagnostics` for regional issues even on exit 0. `Enabled` reports a local
grant. `ActiveRegions` lists the regions whose dependencies and conflicts allow
the approved package to load. Neither field proves a game session loaded it.

Removal returns `Id`, `Digest`, `Removed`, `CleanupPending` and `RetiredFolder`.
If cleanup is pending, the package has left the library. Inspect the reported
retired directory after releasing file locks. Repeating removal is unnecessary.
An unexpected file in a package or update snapshot blocks removal for review.

Run the Windows regression from the checkout with a disposable scratch area
outside it and a CLI build that includes the guest validator.

```powershell
python tools/SlyForgeSDK/guest/tests/package_deploy.py $cli downloads/slyforge-sdk/samples $env:TEMP
```
