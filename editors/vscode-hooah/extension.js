"use strict";

const vscode = require("vscode");
let client = null;

function activate(context) {
  let lc;
  try {
    lc = require("vscode-languageclient/node");
  } catch (_) {
    // Syntax highlighting works with zero dependencies; run `npm install` in this folder to enable `hua lsp`.
    return;
  }

  const cfg = vscode.workspace.getConfiguration("hooah");
  const configured = (cfg.get("executablePath") || "").trim();
  const command = configured || (process.platform === "win32" ? "hua.exe" : "hua");

  const serverOptions = {
    command,
    args: ["lsp"],
    transport: lc.TransportKind.stdio,
  };

  const clientOptions = {
    documentSelector: [{ scheme: "file", language: "hooah" }],
  };

  client = new lc.LanguageClient(
    "hooahLanguageServer",
    "Hooah Language Server",
    serverOptions,
    clientOptions
  );
  client.start();
  context.subscriptions.push({
    dispose: () => {
      if (client) {
        const c = client;
        client = null;
        return c.stop();
      }
    },
  });
}

function deactivate() {
  if (!client) return undefined;
  const c = client;
  client = null;
  return c.stop();
}

module.exports = { activate, deactivate };
