# Cutting a release

How a UA Reforged release is made. Maintainers do this; contributors only need it to understand why the build
scripts are so strict about dates, checksums and file lists.

Principles:

- **No game data anywhere.** Not in the apps, not in the release assets, not in the pack (the pack holds only
  new work and files remade from the originals, each listed with how it was made).
- **Reproducible files.** The same source gives the same zip, byte for byte: one fixed timestamp on every entry,
  normalised file modes, no owner IDs or extra fields, no macOS metadata, a stable entry order.
- **Everything checksummed.** Every downloadable file has a SHA-256, published next to it and built into the
  apps that download it.

## 1. Version and notes

1. Desktop: the last `PortVersion` line in `src/version.h`. Quest: the first one, plus `VERSION` in
   `packaging/quest/build-quest.sh`, `versionName`/`versionCode` in `packaging/quest/AndroidManifest.xml`
   (the version code must go up, or headsets will not update).
2. Release date: `RELEASE_DATE` in `build-mac.sh` and `build-quest.sh`, `FIXED_TIME` in `build-windows.sh`.
   It becomes the one timestamp in every zip and APK entry.
3. Move the `[Unreleased]` items in `CHANGELOG.md` under the new version with today's date.

## 2. Build

From a clean clone of the release commit (no local changes, no untracked files):

```sh
packaging/macos/build-mac.sh                    # build/macos/UA-Reforged-<v>-macOS-arm64.zip (+ .sha256)
packaging/windows/build-windows.sh all          # build/windows/UA-Reforged-<v>-Windows-Setup.exe and -x64.zip (+ .sha256)
UAVR_KEYSTORE=… UAVR_KEY_ALIAS=… UAVR_KS_PASS_FILE=… \
  packaging/quest/build-quest.sh --verify       # build-quest/UA-Reforged-VR-<v>-Quest3.apk (+ .sha256)
```

What makes them reproducible:

- **macOS:** `build-mac.sh` copies the app with `ditto --norsrc --noextattr --noacl`, removes extended
  attributes, signs it ad hoc again, and zips it with `packaging/macos/mkzip.py` (no extra fields, one
  timestamp, modes 755/644, no `__MACOSX` entries).
- **Windows:** every staged file is set to `FIXED_TIME`; the zip is written by a small Python step with the same
  rules. The installer is NSIS with the same staged files.
- **Quest:** `apkzip.py` writes the APK with fixed entry dates and a stable order, then `zipalign -P 16` and
  `apksigner`. The release APK must be signed with the project key, or installed copies cannot update.

Check the builds:

```sh
codesign --verify --deep --strict "build/macos/UA Reforged.app"
unzip -l build/macos/UA-Reforged-*-macOS-arm64.zip | grep -c __MACOSX   # must be 0
```

For the Quest, read the `--verify` output: signature, 16 KB alignment, and no unexpected undefined symbols.

### Windows Defender check

The Windows files are unsigned (a free, open-source build), so Microsoft Defender judges them by their contents
and by machine learning, and a verdict can change with a signature update. `build-windows.sh` gives the engine
(`engine\UA-Reforged-engine.exe`) and the starter (`UA Reforged.exe`) version information, an application manifest,
the source commit time as their build time and a correct header checksum (`Setup.exe` carries NSIS's own header).
Before publishing, check the exact release files on a Windows 10/11 PC with Defender on as Windows sets it
(real-time protection, cloud-delivered protection, automatic sample submission, block at first sight), over ssh
with an administrator account:

```sh
UA_GATE_PC=player@192.168.1.20 tools/defender-gate.sh \
  build/windows/UA-Reforged-0.8.6-Windows-Setup.exe build/windows/UA-Reforged-0.8.6-Windows-x64.zip
# through another machine: UA_GATE_HOP=<ssh host> ; another work folder on the PC: UA_GATE_DIR='D:\UA-Defender-Gate'
```

On the build machine `tools/defender-gate-prepare.py` (python3 + 7-Zip) checks every path in the zip and the
installer, unpacks both, checks that the installer carries exactly the zip's files (plus its own NSIS files) and
writes a manifest with every file's SHA-256. On the PC, in a new run folder, `tools/defender-gate.ps1` prints
Defender's versions and settings, checks the cloud connection (`MpCmdRun -ValidateMapsConnection`), checks that every
listed file is there unchanged and nothing else is, gives each a Mark of the Web (as a browser download gets, so block
at first sight treats it as a file from the internet), scans each file on its own and reads Defender's detection
history for the run folder. Nothing is installed, unpacked or run on the PC; nothing outside the run folder is
written or deleted. The report ends with `GATE-RESULT: PASS|FAIL|ERROR run=<run> exit=<code>`. Exit 0 = pass (the run
folder is removed), 1 = Defender flagged a file, 2 = the check could not be completed (the files were refused, a copy
or the connection failed, no complete report); after 1 or 2 the run folder stays on the PC and its path is printed.
To run the gate on the PC by hand: copy a folder made by `defender-gate-prepare.py --out <folder> <Setup.exe> <zip>`
to the PC, add `defender-gate.ps1` to it, and from an elevated PowerShell run
`powershell -NoProfile -ExecutionPolicy Bypass -File <folder>\defender-gate.ps1 -Work <folder>`.
Keep the gate's output with the release notes; run it again on the day of publishing if the build is older than a day.

If Defender flags a file: do not publish. Report it as a false positive at
<https://www.microsoft.com/en-us/wdsi/filesubmission> (software developer, "incorrectly detected"), with the
detection name, file name and SHA-256, and wait for the verdict or a new signature version before re-running the gate.

Then play each build once: a fresh first launch (throwaway user or data folder), *Get the game*, the pack
download, one level on Original and on High.

## 3. Checksums

Each build script writes a `.sha256` next to its file. For the release, collect them into one `SHA256SUMS`:

```sh
shasum -a 256 UA-Reforged-*.zip UA-Reforged-*.exe UA-Reforged-VR-*.apk UA-Reforged-pack-*.zip > SHA256SUMS
```

`SHA256SUMS` is published with every release (section 5). Players check a download with `shasum -a 256 <file>` (macOS), `Get-FileHash <file>` (Windows PowerShell) or
`sha256sum <file>` (Linux).

## 4. The Reforge pack

The pack is not built in this repository: it is made from the project's own asset sources, and it carries its
own licence (`LICENSE.txt`: Part A CC BY-NC 4.0 for new work, Part B Microsoft's Game Content Usage Rules for
everything remade from the 1998 game).

Each pack version ships:

- `MANIFEST.tsv`: every file with its size, SHA-256, how it was made and its licence part; `PROVENANCE.md`
  explains the classes.
- `LINKS.tsv` and `install-links.sh`: files that are identical across levels are stored once; the install script
  rebuilds the other paths as hard links (`--verify` checks every SHA-256 afterwards).
- Zip parts under 2 GB each, written with the same deterministic rules as the app zips.
- A Quest version with textures re-encoded to ASTC (`tools/vr/make_quest_pack.py`,
  `tools/vr/make_quest_full_pack.py`), because the Quest's GPU cannot use the desktop DDS maps.

After the pack is zipped:

1. Put the new `part <name> <bytes> <sha256>` lines in `packaging/macos/downloads.txt` (Mac and Windows) and the
   Quest lines in `packaging/quest/downloads.txt`. Rebuild the apps: the checksums are built in.
2. Update `pack_parts` (and the Quest entries) in the site's `release/links.json`.
3. For players who already have the previous pack, make a pack update (from 0.8.6 on the desktop apps read it;
   needs Python 3.7 or later): `python3 -I tools/make-pack-patch.py <previous pack folder> <new pack folder> <out>
   --from <old> --to <new> --label "<new> (<date>)"`. It refuses names a launcher would refuse (a part ending in a
   dot, Windows device names such as CON or LPT1, two names that differ only in letter case). Upload the
   zip next to the parts **on the R2 host itself**: the apps fetch pack updates without following any redirect, so a
   GitHub release asset (which redirects) does not work. Then, on the release machine,
   `tools/sign-pack-patch.sh --key-cmd '<prints the update private key>' <zip> <old> <new> <its url>` and add the printed
   entry to `pack_patches` in `release/links.json` (keep the older steps: a player two versions behind takes them in a
   row). links.json must stay under 16 KiB in all (each entry is about 900 bytes; every app rejects a bigger file).
   Never put a number beyond the double range (such as 1e309) anywhere in links.json: Windows apps before 0.8.6 reject
   the whole file then. Upload and check the zip (ranged GET answers 206) before the entry goes live.

## 5. Publish

1. Upload the pack parts and check that a ranged download answers `206` with `application/zip`.
2. Set the download addresses (`url`, `allow_host`, `quest_apk_url`) in the `downloads.txt` files if they moved,
   commit, and rebuild (step 2). Re-check every checksum.
3. Run the Windows Defender check (section 2) on the exact files you are about to upload; it must pass on the
   current signatures.
4. Submit every new Windows file to Microsoft before anything is announced: `engine\UA-Reforged-engine.exe` and
   `UA Reforged.exe` (from the zip) and the `Setup.exe`, at <https://www.microsoft.com/en-us/wdsi/filesubmission>,
   signed in with the project's Microsoft account, as a **Software developer** submission: the file is not malware,
   and the notes say it is a pre-release check of a new release of an open-source GPL-2 game engine built with
   MinGW-w64, with the source address and the file's SHA-256. The form ends with a CAPTCHA, which a person solves.
   Note each submission ID in the release checklist.
5. Tag the release commit `v<version>` and create the GitHub release with the notes, the app files, `SHA256SUMS`
   and, for the Quest, the APK. The GPL source is the tagged commit (each app's `SOURCE.txt` names this repository).
6. Update the site's Downloads page (addresses, checksums, sizes) and `release/links.json`. Set `latest` in
   links.json to the new version for each platform that got it (`"latest": {"mac": {"version": "<version>",
   "url": "<download page>"}, "windows": {...}, "linux": {...}}`), **only once its files are downloadable**: from
   then on, desktop apps older than that version show a "new version" notice at start-up. The url must be https on
   `github.com/ameliaaura/uareforged` or `uareforged.pages.dev`; anything else is ignored (the rest of the file
   still counts). Apps before 0.8.5 ignore the key.
   For one-click updates, sign each platform's file (Mac zip, Windows Setup.exe, Linux AppImage) on the release
   machine and add the printed object as `"update"` inside that platform's `latest` entry:
   `tools/sign-update.sh --key-cmd '<prints the update private key>' <file> <version> mac|windows|linux <release asset url>`.
   It signs a small manifest (name, version, platform, bytes, sha256) with the UA Reforged update key (ECDSA P-256;
   the public half is `update_key` in `packaging/macos/downloads.txt`). Without `update`, the notice offers Download.
7. Update the winget listing: once the Setup.exe is downloadable from the GitHub release, update the
   `AmeliaAura.UAReforged` manifest in microsoft/winget-pkgs (new `PackageVersion`, the release `InstallerUrl`,
   `InstallerSha256` = the Setup.exe's SHA-256 from `SHA256SUMS`) and open the pull request there, for example
   `wingetcreate update AmeliaAura.UAReforged --version <version> --urls <Setup.exe release url> --submit`.
   `update` needs the package to be listed already; until the first listing is merged, the new version goes into
   that first-listing pull request instead (`wingetcreate new <Setup.exe release url>`).
8. Download every asset from its public link, check the SHA-256, and run a fresh first launch once more.

## 6. After the release

- Watch the issues for install problems in the first days.
- If a download address breaks, fix it in the site's `release/links.json` first (the apps read it before every
  download), then in `downloads.txt` for the next release.
