# Development

## Build

```bash
scripts/install.sh --deps-only   # packages
make                             # build
make test                        # every test that needs no privilege
make help                        # other targets
```

In the build directory, the interface uses the helper of the same directory. polkit then asks for the generic
authorization of `pkexec`.

## Tests

| Command | Content |
|---|---|
| `make test` | Unit, interface, command line, scripts, translations |
| `make sanitize` | The same with AddressSanitizer and UndefinedBehaviorSanitizer |
| `make coverage` | Coverage with lcov |
| `make container IMAGE=fedora:latest` | Installation, use and removal in a container |
| `make simulation` | Destructive operations on simulated USB drives, in a virtual machine (KVM) |

**Never test an operation on a drive of your computer.** Use `make simulation`: QEMU emulates the USB drives with files.
To run some groups only: `tests/simulation/vm.py --work DIR run build/src filesystems erasure`. The live drive needs a
Debian Live image: `--iso FILE`. `vm.py --work DIR boot DISK [--bios]` starts a computer from a created drive.

## Rules

- C++23, `clang-format`, no warning. Errors are returned with `Result<T>`.
- `src/core` contains no widget. Texts of the core are written in `USK_TEXT("…")`, texts of the interface in `tr("…")`.
- Access to the system goes through a port, so that a test can replace it.
- An operation on a drive is a new type in `StorageOperation`, a function in `Plan.cpp`, and its steps. The compiler
  shows the places to complete.
- A passphrase is a `Secret`, and goes to a program through its standard input or a key file in memory.
- Comments and documents are in technical US English.

## Adding something

| Element | Where |
|---|---|
| File system or option | `FilesystemCatalog.cpp`: the interface, the command line and the validation follow |
| Kind of device | `DeviceKind`, `DeviceClassifier.cpp`, and a class in `Inspector.cpp` |
| File format | A class in `FormatParser.cpp`, registered in the constructor of `FormatRegistry` |
| Dependency | `checkDependencies()`, and `package_list` in `scripts/lib/common.sh` |
| Language | `Languages.cpp`, `LANGUAGES` in `tools/translations.py` |

## Translations

```bash
make translations                          # extracts the new texts, then verifies
tools/translations.py export fr texts.json # to translate outside of Qt Linguist
tools/translations.py import fr texts.json
```

The test `translations` fails when a text is missing or when its arguments differ.

## Documentation

`make screenshots` regenerates `docs/images` with a simulated computer. `make pdf` runs `tools/docs/build_pdf.py`, which
needs pandoc, Node.js and Chrome or Chromium. The first run downloads Mermaid from the npm registry.
