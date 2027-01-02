# FM-textedit

`use textedit` is a multi-line text editor widget drawn over `ui` (`needs: ["ui"]`): give it a `ui.Ui`, a text and a box.

- **Loop:** `e = textedit.handle(u, e, ev)` for every event of `u.step`, then `textedit.draw(u, e)` and `u.present()`. `draw` paints only its box and leaves no clip behind.
- **Make:** `textedit.new(text, x, y, w, h)` -> `textedit.Editor` (focused, wrapping, 15 px), `set_text(e, text)` (forgets history), `place(e, x, y, w, h)`, `set_wrap(e, on)`, `set_font(e, px)`. Each returns the editor: assign it.
- **Read:** `text(e)`, `selected(e)`, `has_selection(e)`, `pos_at(e, x, y)` -> `Pos`; fields `cursor`, `anchor` (`line`, `col`, from 0), `revision` (rises when the text changes), `focused`, `lines` (read only).
- **Change:** `insert(e, s)` (replaces the selection), `undo(e)`, `redo(e)`, `select_all(e)`, `move_to(e, line, col, extend)`, `scroll(e, rows)`.
- **Look:** set `e.theme`, a `textedit.Theme`; `textedit.light()` is the default (`background`, `text`, `border`, `focus`, `selection`, `selection_idle`, `caret`, `track`, `thumb`).
- **Keys:** arrows, Home, End, PgUp, PgDn; Shift selects; Ctrl+Left/Right by word, Ctrl+Home/End to the ends. Backspace, Delete (Ctrl: a word), Enter, Tab. Ctrl+A/C/X/V, Ctrl+Insert, Shift+Insert, Shift+Delete, Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z. macOS Command is Ctrl.
- **Mouse:** click places the cursor (Shift extends), drag selects, double click takes a word, the wheel scrolls, the bar at the right jumps and drags.
- **Text:** a column counts characters, so UTF-8 is never split; combining marks, emoji modifiers, joined emoji and flags move as one. CRLF text comes back as CRLF; a lone `\r` becomes a line end. Typing is undone a word at a time; 2000 steps are kept.
- **Focus:** a click inside focuses, a click outside unfocuses; an unfocused editor ignores keys and text. Several editors: pass every event to each. Events of a second window (`w<id>:`) are ignored: strip the prefix first.
- **Size:** only visible rows are laid out. A line of 100 000 characters is wrapped again after each change to the text.

**Limits of `ui`:** dragging scrolls only as the pointer moves; no scroll sideways by wheel; no I-beam pointer, window focus events or input-method preview; `paste:` events are ignored (Ctrl+V reads `clip_get`). The caret does not blink.

**Common mistakes:** dropping the result of `handle`; calling `u.tick` for the editor (it needs none); inserting text from the `paste:` event too, which pastes twice.

```
use textedit
use ui

rule typed(u ui.Ui) Text
    e = textedit.new("world", 0, 0, 400, 200)
    u.fake_event("text:hello ")
    ev = u.step(0)
    e = textedit.handle(u, e, ev)
    textedit.draw(u, e)
    textedit.text(e)
end

>> typed(ui.fake([0, 0, 800, 600])) == "hello world"
>> textedit.text(textedit.undo(textedit.insert(textedit.new("b", 0, 0, 99, 99), "a"))) == "b"
```
