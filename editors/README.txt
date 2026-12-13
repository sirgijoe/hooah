Editor support for Hooah (.hua). No build step.
  hooah.tmLanguage.json   TextMate grammar (also usable by Sublime Text, Zed and others that read TextMate grammars).
  vscode-hooah/           a VS Code extension: copy the folder to ~/.vscode/extensions/ (Windows: %USERPROFILE%\.vscode\extensions\) and restart.
Format on save is not wired; run `hua fmt file.hua` (sh hua.sh fmt file.hua).
The copy of the grammar inside vscode-hooah/syntaxes must equal hooah.tmLanguage.json (tests check it).
