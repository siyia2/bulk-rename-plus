# bulk-rename-plus
Tiny and Powerful C++ cmd tool to rename recursively paths on Linux, useful for batch renaming.

The renamer first discovers reachable directories, then rescans and processes parent directories from deepest to shallowest. It plans and applies moves in bounded batches of parent directories, freeing each batch before continuing. A plan stores basenames and one shared parent path instead of full source and destination paths for every entry. This avoids retaining rename plans for the whole tree; memory grows with the number of discovered directories and the largest individual directory being planned. Large sibling groups share name planning across available workers in jobs of up to 512 names. Sequence numbers are assigned from each sorted sibling group before its moves are applied. Separate directories at the same path depth can be processed concurrently, with larger move groups scheduled first. Inside one directory, a single worker applies moves in dependency order. Use `OMP_NUM_THREADS` to limit the team size.

Existing destinations are protected by Linux `renameat2(RENAME_NOREPLACE)`. Conflicting names, cycles of occupied names, unsupported filesystems and other failures are reported on stderr and produce a nonzero exit status. Independent renames can still succeed. `-c` transforms entries below each input directory; the input directory itself is unchanged. `-cp` also transforms each input directory. By default, an input path containing a symlink component is skipped, including spellings such as `Alias/./`. Without `-sym`, symlink entries found during traversal are skipped. With `-sym`, a directory link can lead outside an input tree; each resolved directory is scanned once, and renaming a symlink entry preserves its stored target text. Dangling and self-referential symlinks are treated as file entries with `-sym`.

`-d0` leaves directory contents alone. `-cp` can still rename the input directory itself. `-d1` includes its immediate children. Specify the depth as either `-d1` or `-d 1`.

### Restoring original names

For exact undo, supply a **new journal file outside the rename tree** when running the original command. Use the same journal to restore names. Directory arguments to the renamer end in `/`.

```sh
bulk_rename++ -ni --journal ./photos.undo -cp lower ./Photos/
bulk_rename++ --undo ./photos.undo
```

The journal records the original filename bytes for every successful move, including files, directories and symlink entries. Undo replays moves in reverse order, including successful moves from a partially failed batch. It stops on an occupied original name or a missing or mismatched renamed entry. Resolve the conflict and rerun the same undo command. Completed records are consumed. Keep the tree in place, avoid concurrent modifications, and use only your own trusted journal. Identity checks use device and inode numbers, which the filesystem can reuse after deletion. The journal restores names only. It is not a backup or a power-loss transaction. Recording serializes individual rename calls and syncs journal records to disk.

Modes such as `rsequence` work from the current spelling, even on files renamed by another tool. If `sequence` changed `52_Intro` to `001_Intro`, then `rsequence` produces `Intro`. Running `--undo` immediately after the recorded `sequence` batch restores `52_Intro`. For example, both `A B` and `A_B` yield `A_B` under `snake`. Removing sequence prefixes, date suffixes or `.bak` can also remove text present before the batch. Case normalization, word joining, extension removal and character filters all discard information. The `reverse` case toggle uses reciprocal Unicode case pairs and preserves characters with asymmetric mappings, including Greek final sigma.

Only entries whose transformed names differ are submitted for renaming. Renames use filesystem metadata operations and preserve file contents, hard links and symlink target text.

Default and recommended installation path is `~/.local/bin/bulk_rename++`, no need to run as `ROOT` unless of course you know what you are doing.

#### Median benchmark results derived from three consecutive runs, conducted on the same ~50GB HDD path:

`bulk-rename-plus v1.0.0`

Renamed to upperCase: 20249 file(s) and 2124 folder(s) from 1 input path(s) in 0.9 second(s)

`bulk-rename-plus v1.4.4`

Renamed to upperCase: 20249 file(s) and 2124 folder(s) from 1 input path(s) in 1.6 second(s)

`bulk-rename-plus v1.5.2`

Renamed to upperCase: 20249 file(s) and 2124 folder(s) from 1 input path(s) in 2.5 second(s)

`bulk-rename-plus v1.5.3+`

Renamed to upperCase: 20249 file(s) and 2124 folder(s) from 1 input path(s) in 1.1 second(s)

## How to use:

```text
bulk_rename++ [OPTIONS] {-c|-cp|-ce} MODE DIR/ [DIR/ ...]
bulk_rename++ --undo FILE
```

Options: 
- `--journal FILE` records a rename batch in a new file outside the rename tree.
- `--undo FILE` immediately restores names from that journal. Supply the journal as its only argument.
- `-d N` or `-dN` sets recursion depth; `0` leaves contents untouched, and `1` includes immediate children.
- `-fi` stands for exclusive file renaming (optional).
- `-fo` stands for exclusive folder renaming (optional).
- `-ni` stands for enabling headless mode (optional).
- `-sym` stands for treating symlinks like regular files or folders (optional).
- `-c` option stands for case set.
- `-ce` option stands for case set for file extensions.
- `-cp` also renames each explicitly supplied input directory when folders are selected; `-fi` excludes them.
- `-v` or `--verbose` option stands for enabling verbose output without skipped files/folders (optional).
- `-vs` option stands for enabling verbose output with skipped files/folders (optional).
- `-vso` option stands for enabling verbose output with skipped files/folders only (optional).
- `--version` print version.

### Current suported case modes: 

#### Regular CASE Modes:
- `title`      Convert names to titleCase (e.g., test => Test)
- `upper`      Convert names to upperCase (e.g., Test => TEST)
- `lower`      Convert names to lowerCase (e.g., Test => test)
- `reverse`    Reverse current case in names (e.g., Test => tEST)
#### Special CASE Modes:
- `snake`      Convert names to snakeCase (e.g., Te st => Te_st)
- `rsnake`     Replace underscores with spaces (e.g., Te_st => Te st)
- `kebab`      Convert names to kebabCase (e.g., Te st => Te-st)
- `rkebab`     Replace hyphens with spaces (e.g., Te-st => Te st)
- `camel`      Convert names to camelCase (e.g., Te st => teSt)
- `rcamel`     Split at uppercase letters and lowercase the words (e.g., TeSt => te st)
- `pascal`     Convert names to pascalCase (e.g., Te st => TeSt)
- `rpascal`    Split at uppercase letters and lowercase the words (e.g., TeSt => te st)
- `sentence`   Convert names to sentenceCase (e.g., Te st => Te St)
#### Extension CASE Modes:
- `bak`        Add .bak on file extension names (e.g., Test.txt => Test.txt.bak)
- `rbak`       Strip the final .bak extension (e.g., Test.txt.bak => Test.txt)
- `noext`      Remove file extensions (e.g., Test.txt => Test)
#### Numerical CASE Modes:
- `sequence`  With `-c`, prefix names in alphabetical order (e.g., Test => 001_Test). Each directory numbers its eligible files and folders separately. Ordering uses case-sensitive byte order after stripping an existing digits-and-underscore prefix. Ties use the original name. Each group uses at least three digits, expanding together above 999 entries.
- `rsequence` Strip a leading run of digits followed by an underscore (e.g., 001_Test => Test)
- `date`       Append current date to names (e.g., Test => Test_20240215)
- `rdate`      Strip an underscore and eight trailing digits (e.g., Test_20240215 => Test)
- `rnumeric`   Remove numeric characters from names (e.g., 1Te0st2 => Test)
#### Custom CASE Modes:
- `rbra`       Remove [ ] { } ( ) from names (e.g., [{Test}] => Test)
- `roperand`   Remove - + > < = * from names (e.g., =T-e+s<t> => Test)
- `rspecial`   Remove special characters from names (e.g., Tes\t!@#$%^|&~`'\"\";? => Test)
- `swap`       Alternate letters starting uppercase (e.g., Test => TeSt)
- `swapr`      Alternate letters starting lowercase (e.g., Test => tEsT)

Letter conversions use the Linux C.UTF-8 locale and simple single-code-point case mappings. Invalid UTF-8 bytes pass through unchanged in letter conversions. The `rspecial` filter keeps Unicode letters and zero-width non-control characters, including combining accents. Camel and Pascal modes and their reverse forms preserve the last file extension exactly. A leading dot alone does not start an extension.

For more help and usage examples:

bulk_rename++ -h or bulk_rename++ --help.
##### Tips:
To improve the performance and compatibility of windows apps on a case sensitive linux file system with wine, use `lower` case mode exclusively.
More info here: https://wiki.winehq.org/Case_Insensitive_Filenames.

### Ways to install:

1. Download binary from latest release.
2. Download from source and compile with `make`.
3. If on arch, or on an arch based distro with `yay -S bulk-rename-plus`





### Tests

Run `make test` to build the renamer and run all 28 CLI regression tests with the C++17 runner. The transformation matrix checks the expected file and folder names for every accepted mode in each compatible operation scope, with all verbose settings, symlink handling both disabled and enabled, and depths 0, 1, 2 and unlimited. Other tests cover destination conflicts, dangling links, undo journals, traversal depths, Unicode filenames, headless verbose sequence output and interruption behavior. Set `OMP_NUM_THREADS` to exercise a specific worker limit.

To compare two builds, run `make benchmark-runner`, then `./obj/tests/benchmark_threads /path/to/old/bulk_rename++ ./bulk_rename++`. The benchmark creates temporary flat, wide, deep, four-directory and uneven trees, runs a warm-up and five timed repetitions per worker limit, and reports median elapsed milliseconds. Set `TMPDIR` to select the filesystem.
