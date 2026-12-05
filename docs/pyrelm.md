# pyrelm

`pyrelm` is the PyPI package fetcher that ships with Pyrel. It is a migration
tool: it downloads a Python distribution, unpacks it into a project-local
directory and records the result. Pyrel does not execute Python wheels, so the
downloaded source is there to be ported, not imported directly.

## Commands

```
pyrelm install <name[==version]> [--target dir] [--no-deps] [--source]
pyrelm download <name[==version]> [-d dir] [--source]
pyrelm list [--target dir]
pyrelm path <name> [--target dir]
pyrelm uninstall <name> [--target dir]
pyrelm --version
```

`install` prefers a `py3` wheel tagged `any` and falls back to the source
distribution. `--source` reverses that preference. Simple dependencies from
`requires_dist` are installed recursively, up to four levels deep; dependencies
with platform, interpreter or extra markers are skipped rather than guessed.

`list` reads the manifest, `path` prints where a named package landed, and
`uninstall` removes that directory and manifest entry.

## Locations

The default install target is `./pyrel_packages`. The download cache is
`~/.cache/pyrelm`. Override either with `PYRELM_TARGET` and `PYRELM_CACHE`, or
pass `--target` on the command line.

The manifest is a JSON file named `.pyrelm.json` in the target directory. It
records the canonical package name, version, unpacked folder and original
artifact filename.

## Safety

Artifacts are capped at 64 MiB. Archive entries containing absolute paths or
`..` segments are rejected before extraction. Downloads use the standard
library's TLS verification. `pyrelm` never runs setup scripts or downloaded
code.

## Example

```
pyrelm install six --no-deps
pyrelm list
PYREL_PATH="$(pyrelm path six):$PYREL_PATH" pyrel run app.pyl
```
