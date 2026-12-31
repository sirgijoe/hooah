# Hooah for VS Code

Provides syntax highlighting and Language Server (`hua lsp`) integration (diagnostics, hover, go-to-definition, document outline) for `.hua` files.

## Install

- **Syntax highlighting only (zero build step):** copy this folder into `~/.vscode/extensions/hooah-0.2.0`.
- **Full LSP support:** run `npm install` inside this folder, ensure `hua` (or `hua.exe`) is on `PATH` (or set `hooah.executablePath` in VS Code settings), and copy/symlink this folder into `~/.vscode/extensions/hooah-0.2.0`.
