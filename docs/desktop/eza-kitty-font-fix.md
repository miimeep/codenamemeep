# eza icons in Kitty (desktop fix carried over from dot-changes)

Not part of the daemon: two user config files that `dot-changes`'
`eza-icons-kitty-font-fix.txt` describes and `apply-dot-changes.sh` applies.
codenamemeep never edits them; `install.sh` (Module 24) only offers to.

## `~/.config/eza/theme.yml` (created)

```yaml
filenames:
  Downloads: {icon: {glyph: "\U000F01DA"}}
```

U+F01DA is the Nerd Font Material Design "download" icon.

## `~/.config/kitty/kitty.conf` (modified)

```
font_family JetBrains Mono
symbol_map U+F000-U+F3FF,U+F400-U+F67F Symbols Nerd Font Mono
```

`JetBrains Mono Nerd Font` is not installed on these systems: only plain
JetBrains Mono and the standalone Symbols Nerd Font are. With the old name
Kitty fell back to its default font and Nerd Font private-use glyphs showed as
blanks; the `symbol_map` sends those code points to Symbols Nerd Font Mono.

Apply with `kitty @ load-config` or a new Kitty window.
