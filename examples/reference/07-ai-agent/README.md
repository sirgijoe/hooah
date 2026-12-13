# 07 AI agent (like Joe)

A tool-using agent loop, written entirely in Hooah. The model returns a typed `Step` (tool name plus JSON
arguments); the agent runs the tool, records what it saw and asks again until `finish` or the step limit.

Proves these capabilities work together:
- `ai` (`model.ask<Step>` checked against a record, `ai.Unavailable` / `ai.BadReply` handled; tests use `ai.fake`)
- `json.Value` inside a record (`args`) read with `.get(..)` and `.as_text`
- `fs` (`read_file`), `http` (`fetch`; a url with no route is an observation, not a crash) and `proc` streaming
  (`start`, `read_line`, `wait`, `close`) behind fakes
- every authority is a parameter, so the whole loop runs in tests with no model, network or process

Run (needs a real model): `./hua.sh run examples/reference/07-ai-agent/agent.hua -- what is in notes.txt`
Test: `./hua.sh test examples/reference/07-ai-agent/agent.hua`

Gaps: none for the loop. The prompt is not visible to `ai.fake`, so tests check the log and answer, not the prompt text.
