# Icon sources

The Shelf UI uses Google's Material Symbols as its one icon family.

- `MaterialSymbolsOutlined.ttf`
- `MaterialSymbolsOutlined.codepoints`

Both files come from the `google/material-design-icons` repository, from the
`variablefont` directory:

- `MaterialSymbolsOutlined[FILL,GRAD,opsz,wght].ttf`
- `MaterialSymbolsOutlined[FILL,GRAD,opsz,wght].codepoints`

The UI only ships the generated PNGs in `assets/icons/`; the 10.7 MB variable font
is kept here so the generated set can be reproduced and reviewed.  The Material
Icons font (`MaterialIcons-Regular.ttf`) remains only for older status/demo
utility scripts.

`tools/make_ui_icons.py` renders the current UI icon set from the variable font:

```sh
python tools/make_ui_icons.py
```

The generator uses the Material Symbols `FILL`, `GRAD`, `opsz` and `wght` axes.
The default is the outlined style (`FILL=0`, `wght=400`), 24 dp optical size,
rendered white at 48 px so LVGL can scale it to the requested display size.
`*_fill` variants are used for selected/toggled states and the music transport
controls (play/pause/previous/next). The white buttons in the music WPS overlay
recolour the filled glyph to a dark ink colour for contrast.

`tools/make_demo_apps.py` uses the same variable font for the launcher app
icons, with `FILL=1`, `opsz=48` and `wght=500` for a filled app-identity style.

The fonts are licensed under the Apache License, Version 2.0; see `LICENSE`.
