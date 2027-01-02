# FM-menus

`use menus` is a drop-down choice list and an in-window menu bar drawn over `ui` (a plugin that uses it lists `ui` in `needs`). Values go in, new values come out: keep them in `main`'s loop, give them each event of `u.step`, draw them before `u.present()`.

```
use menus

rule main(sys)
    u = sys.ui
    t = menus.theme(14)
    u.resizable()
    if not u.open("demo", 640, 480)
        return
    end
    save = menus.with_shortcut(menus.item("Save", "save"), "Ctrl+S")
    file = menus.submenu("File", [save, menus.separator(), menus.item("Quit", "quit")])
    m = menus.bar([file], 640, 480, t)
    d = menus.dropdown(["red", "green", "blue"], 20, 60, 200, t)
    d = menus.dropdown_window(d, 640, 480)
    while true
        ev = u.step(100)
        if ev == "quit"
            break
        end
        now = sys.clock.now_ms
        // an open list is on top: it sees events first
        top = d.open
        if top
            d = menus.dropdown_event(d, ev, u.mods())
        end
        if not (top and d.used)
            m = menus.bar_event(m, ev, u.mods(), now)
            // read `chosen` right after the call: it lasts until the next one
            if m.chosen == "quit"
                break
            end
            if not top and not m.used
                d = menus.dropdown_event(d, ev, u.mods())
            end
        end
        u.clear(t.bg)
        menus.bar_draw(m, u)
        menus.dropdown_draw(d, u)
        menus.dropdown_draw_list(d, u)
        menus.bar_draw_popups(m, u, now)
        u.present()
    end
end
```

Give an event first to what is open, and to the rest only when `used` is false. Draw lists and popups after all else. `theme(px)` gives a `Theme` (`px bg fg dim border hover press focus tip_bg`, `0xRRGGBB`): change its fields before making the widgets. After a `scale:` event, make them again with another `px`.

**Drop-down** (`Dropdown`): `dropdown(items [Text], x, y, w, theme)`, `dropdown_window(d, w, h)` (the window's size; `resize:` events update it), `dropdown_focus(d, on)` (a click focuses it too; Tab order is yours), `dropdown_items(d, items)`, `dropdown_select(d, i)`, `dropdown_text(d)` -> `Text`, `dropdown_close(d)`, `dropdown_event(d, ev, mods)`, `dropdown_draw(d, u)`, `dropdown_draw_list(d, u)`, `dropdown_list(d)` / `dropdown_rows(d)` (where the list is). Read `d.selected` (`Int?`), `d.changed`, `d.used`, `d.open`.
- Closed and focused: Enter, Space, Up, Down open it; typing opens and filters.
- Open: typing or paste filters (case ignored, anywhere in the item), Backspace, Delete (clears); Up, Down, PgUp, PgDn, Home, End; Enter picks; Escape, Tab, a click outside or on the box close. Click a row, or press and drag to it; wheel and scroll bar move. At most 8 rows; above the box when there is more room there.

**Menu bar** (`Bar`), along the top of the window: `bar(items [Item], win_w, win_h, theme)`, `bar_event(m, ev, mods, now_ms)`, `bar_draw(m, u)`, `bar_draw_popups(m, u, now_ms)`, `bar_height(m)`, `bar_active(m)`, `bar_close(m)`, `bar_popup(m, level)`, `bar_tip(m, now_ms)`. Read `m.chosen` (an item's id, `""` none), `m.used`.
- Entries: `item(label, id)`, `submenu(label, items)`, `separator()`, `with_shortcut(it, keys)`, `with_tip(it, text)`, `disabled(it)`. A top item with no submenu is a button.
- Shortcuts are shown and handled, menus open or not: `Ctrl+S`, `Ctrl+Shift+S`, `Alt+X`, `F5`, `Delete` (Del, Ins, PgUp, PgDn, Esc too). A letter or digit needs Ctrl or Alt. Disabled ones do nothing. With a text field of your own, let it have Delete and the like first. On macOS Command is Ctrl.
- F10 takes the bar, Alt+first letter opens a title. Arrows move (skipping separators and disabled), Right / Left enter and leave submenus or change menu, Home, End, Enter, Space; Escape goes up one level; Tab, F10, a click outside close all.
- Tooltips show after 500 ms of rest: redraw while idle (`u.step(100)` or `u.tick`). Submenus open on hover, at once; they go left or upwards near an edge.

**Limits** (what `ui` does not offer): nothing is drawn outside the window; no event tells that the window lost focus, so a menu stays open until Escape or a click in the window; the window's size is not asked for, you pass it; the pointer's shape never changes. Titles past a narrow window's edge are cut (keys still reach them).
