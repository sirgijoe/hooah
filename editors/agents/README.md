# Hooah for coding agents

Two files to drop into a project that has `.hua` code. `hua` has to be on your `PATH`.

| File | What to do with it |
|---|---|
| `hooah-instructions.md` | Append it to the file your agent reads at the start: `CLAUDE.md` (Claude Code), `AGENTS.md` (Codex and others) or your Cursor rules. |
| `mcp.json` | Gives the agent Hooah's tools over MCP. Claude Code: save it as `.mcp.json` in the project. Cursor: `.cursor/mcp.json`. |

Codex keeps MCP servers in `~/.codex/config.toml` instead:

```toml
[mcp_servers.hooah]
command = "hua"
args = ["mcp", "--root", "."]
```

The MCP server reads and writes only inside `--root`. The commands behind it are described in [`docs/AGENT-WORKFLOW.md`](../../docs/AGENT-WORKFLOW.md).
