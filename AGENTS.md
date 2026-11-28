# Repository notes

Total Commander WCX plugin that exposes a Firefox `places.sqlite` profile as an
archive of `.url` files.

## Build

CI (`.github/workflows/build.yml`) builds both targets with MinGW-w64 from MSYS2:

```
gcc -c sqlite3.c -o sqlite3-x64.o -O2 -I. -DSQLITE_THREADSAFE=0 \
    -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_DEPRECATED -DSQLITE_DEFAULT_MEMSTATUS=0
g++ -std=c++17 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -shared \
    -o places_wcx.wcx64 places_wcx.cpp sqlite3-x64.o -I. places_wcx.def \
    -static -static-libgcc -static-libstdc++ \
    -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic -Wl,-Bstatic -Wl,--kill-at
```

The 32-bit build uses `i686-w64-mingw32-g++`, `sqlite3-x86.o` and writes
`places_wcx.wcx`. `places_wcx.def` lists the 19 exports; CI diffs the real export
table against it, so a new entry point must be added there too.

`sqlite3.c`/`sqlite3.h` are downloaded at build time and are not in the repo.

## Total Commander traps

- `SetProcessDataProcW`/`SetChangeVolProcW` are called with the placeholder handle
  `-1` before packing and deleting, when no archive is open. Never dereference a
  handle without checking it against the registry in this file.
- The number in `[PackerPlugins]` of `wincmd.ini` is the mask cached from
  `GetPackerCaps` (1 new, 2 modify, 4 multiple, 8 delete, 16 options, 32 mempack,
  64 by content, 128 search, 256 hide, 512 encrypt); this plugin needs 79.
  Total Commander only calls `GetPackerCaps` when the plugin is added, so a stale
  mask keeps the old behaviour after a rebuild, and an empty number disables the
  plugin completely ("No program associated with ..."). Fix it by writing 79 into
  the entry, or by removing and re-adding the plugin.
- Replacing the DLL while Total Commander runs changes nothing: Windows keeps the
  loaded copy. Restart Total Commander after every rebuild.
- Packing into an archive requires the new bit; modifying an existing one also
  needs the modify bit. Without them TC answers "Function not supported!".
- Deleting a folder sends the mask `Folder\*.*`, which means the folder and
  everything below it.
- `tHeaderDataExW::FileTime` is a DOS timestamp with the date in the high word
  (`date << 16 | time`).
- The panel only carries name, size, date and attributes, so that is all a WCX
  can put in front of the user. `ReadHeaderExW` therefore reports the date of the
  last visit in `FileTime` (falling back to the date the bookmark was added) and
  writes the details into the per-entry comment: `url | visits: N | last: ... |
  added: ...` for bookmarks, `folder | entries: N | added: ...` for folders.
  Total Commander hands the comment buffer in `CmtBuf`/`CmtBufSize`, so both must
  be saved before `ZeroMemory` wipes the header. Whether TC shows that comment
  for plugin archives in its comment column (`[=tc.comment]`) still needs a check
  on Windows.
- Optional profile columns (`position`, `dateAdded`, `visit_count`,
  `last_visit_date`) are probed with `HasColumn` and replaced by constants when a
  profile is too old, so a partial schema still produces a listing.
- Renaming inside the archive (F6/Shift+F6) is not possible for a WCX plugin.
  Total Commander shows "Function not supported!" and never calls the plugin:
  the log stays silent and even `CanYouHandleThisFileW` is not reached. The
  capability mask is not the reason. Masks 79, 111, 223 and 65279, a mask cached
  in `[PackerPlugins64]`, and stubs for `StartMemPack`/`PackToMem`/`DoneMemPack`,
  `ConfigurePacker`, `GetPackerFileExt` and `GetBackgroundFlags` all give the
  same answer, while the 7-Zip plugin renames with the same mask of 79. The
  deciding factor is the format: TC renames only what it can write itself. A 7z
  archive opened through the 7-Zip plugin (its Alt+Enter page reads
  `Packer: 7zip (dll)`) renames fine, a RAR archive in TC's read-only unpacker
  does not. The WCX API has no rename entry point even in SDK 2.21, so this is a
  Total Commander limitation, not something the plugin can fix.
- Renaming still works through the copy machinery, in one dialog: select the
  entry, press F6 (F5 works too), and type the full target path *inside the same
  archive* with the new name, e.g.
  `Z:\...\bookmarks.places\Folder\New name.url`. TC unpacks the entry to a temp
  file, calls `PackFilesW` with the new name and `DeleteFilesW` for the old one,
  so the bookmark is renamed. The long way, when the dialog is not an option,
  is F5 out, Shift+F6 on the copy, F5 back in and F8 on the old entry.

## Content plugin (WDX)

`places_wdx.cpp` builds `places_wdx.wdx64` and `places_wdx.wdx`, a content
plugin with the fields `url`, `title`, `folder`, `host` (text), `visits`
(numeric) and `lastvisit`, `added` (datetime). It never opens the profile: the
packer plugin writes a `[Places]` section into every `.url` it produces
(`Title`, `Folder`, `Visits`, `LastVisit`, `Added`, `Id`), and the content plugin
parses whatever file Total Commander hands over. The dates are stored as local
`YYYY-MM-DD hh:mm`, while TC wants UTC `FILETIME`, so `LocalFileTimeToFileTime`
runs on the way out. Windows ignores the extra section, so the files stay valid
`.url` shortcuts.

The detection string is `EXT="URL"`, so the plugin answers only for `.url` files.
It is registered in `wincmd.ini` as `[ContentPlugins] 0=...\places_wdx.wdx64`,
and columns are addressed as `[=places_wdx.url]`, `[=places_wdx.visits]` and so
on. Every call is logged (the first 200 only) to `%TEMP%\places_wdx.log`; that
log is how to find out whether TC queries content plugins for entries *inside* an
archive, which the SDK docs suggest it does not (they point at
`contflags_passthrough_size_float` as the workaround for archives). Inside the
archive the per-entry comment therefore stays the channel that always works.

## Testing

Total Commander runs under Wine for manual checks: install the plugin, point it
at a copy of `places.sqlite`, then exercise list, extract, F5/F7 (pack, new
folder) and F8 (delete). The plugin logs to `%TEMP%\places_wcx.log`.
