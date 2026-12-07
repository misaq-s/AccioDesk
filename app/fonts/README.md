# Bundled fonts

| File | Font | License |
|---|---|---|
| `AccioInter-Regular.ttf`, `AccioInter-SemiBold.ttf` | Inter 4 (static), family name changed to **"Accio Inter"** | SIL OFL 1.1, `Inter-LICENSE.txt` |
| `Vazirmatn-Regular.ttf`, `Vazirmatn-SemiBold.ttf` | Vazirmatn | SIL OFL 1.1, `Vazirmatn-OFL.txt` |
| `Phosphor.ttf`, `Phosphor-Fill.ttf` | Phosphor icons 2.1 | MIT, `Phosphor-LICENSE.txt` |

## Why Inter has another family name

When a font with the family name "Inter" is also installed in Windows (for example the variable
Inter from Google Fonts), Qt mixes the two fonts: text is shaped with the glyph numbers of one
font and drawn with the other, so letters and digits come out wrong ("2026" was drawn as "3238").
This was seen on 2026-11-13 with Qt 6.12 and the DirectWrite and FreeType font engines; only the
old GDI engine drew the text correctly.

The bundled files therefore carry their own family name, which no installed font has. They are
the original Inter files with a changed `name` table only (name ids 1, 3, 4, 6 and 16); glyphs
and metrics are untouched. The OFL allows this: Inter declares no Reserved Font Name, and the
license file stays next to the fonts.

To make the files again from a new Inter release:

```
node tools/rename-font-family.js Inter-Regular.ttf app/fonts/AccioInter-Regular.ttf "Inter" "Accio Inter"
node tools/rename-font-family.js Inter-SemiBold.ttf app/fonts/AccioInter-SemiBold.ttf "Inter" "Accio Inter"
```

Vazirmatn has the same risk when a user has installed it; it was not installed on the test
machine, so this was not checked. If it shows the same problem, rename it in the same way.
