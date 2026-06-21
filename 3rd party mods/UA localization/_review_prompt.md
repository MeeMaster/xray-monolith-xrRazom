# Cowork prompt — Ukrainian localization audit & repair (Anomaly / xrRazom)

> Paste everything below the line into a fresh Claude Code / cowork session.
> It is self-contained. Designed for a long, heavy run; files are independent so
> you may fan out across them with subagents.

---

You are auditing and repairing the **Ukrainian text localization** for STALKER Anomaly
against the **vanilla English + Russian** source text. Work methodically; this is a heavy,
unattended run and correctness matters more than speed.

## 0. Hard constraints — read first

1. **Encoding is `windows-1251` (Cyrillic).** Every text XML begins with
   `<?xml version="1.0" encoding="windows-1251"?>`. If you read these files as UTF-8 you
   will see mojibake (`����`). **Never** edit the raw Cyrillic files with the plain
   Read/Write/Edit tools — that corrupts them. Use the conversion pipeline in §3.
2. **Never modify the originals.** All edits go into a separate output folder (§2).
3. **Preserve the encoding on write.** Output files must stay `windows-1251` with the same
   XML declaration. Do not emit a UTF-8 BOM. Do not change the declaration.
4. **Preserve structure.** Keep every `<string id="...">` and its `id` exactly. Never drop,
   reorder, rename, add, or merge string ids. You only change the contents of `<text>...</text>`
   (and surrounding indentation), never the id set.
5. **Preserve in-string markup.** The color codes `%c[ui_gray_2]`, `%c[d_purple]`,
   `%c[0,255,255,255]`, etc., the line-break token `\n`, the bullet `•` (0x95), and any
   printf placeholders (`%s`, `%d`, `%c`, `$$`) must survive your edits. The *count* of `\n`
   tokens and `%c[...]` tags should only change when you are deliberately adding the
   attachments block (§4B) — log every such change.
6. **Editorial / political localization is intentional — do not "fix" it.** e.g. the
   translator deliberately uses `країна 404` in place of "СРСР/USSR/Russia" and renames some
   manufacturers. Leave these alone. Only fix genuine correctness errors (§4C).

## 1. Inputs

- Vanilla **English** (structural + meaning reference):
  `C:\tmp\anomaly_unpacked\configs\configs\text\eng\`
- Vanilla **Russian** (PRIMARY meaning reference — the UA was translated from Russian):
  `C:\tmp\anomaly_unpacked\configs\configs\text\rus\`
- UA localization **source** (read-only):
  `C:\Users\riabk\Desktop\prison\xray-monolith-xrRazom\3rd party mods\UA localization\gamedata\configs\text\ukr\`

> If the vanilla unpacked folder is missing in this environment, stop and report it —
> do not invent source text. (It is unpacked from the game `.db` archives with converter.exe.)

**Scope = the 137 UA files that have a vanilla English counterpart by filename.** Compute the
set with: `comm -12 <(ls <eng> | sort) <(ls <ukr> | sort)`. Process only those. UA files with
no vanilla counterpart (3rd-party-mod localizations) are OUT of scope — ignore them.

## 2. Output

Create:
`C:\Users\riabk\Desktop\prison\xray-monolith-xrRazom\3rd party mods\UA localization\gamedata\configs\text\ukr_fixed\`

Copy each in-scope UA file there first (byte-for-byte), then apply your fixes **in the copy**.
A file with zero findings is still copied (unchanged) so `ukr_fixed\` is a complete drop-in set.

Also write a human-readable report:
`...\ukr_fixed\_REVIEW_REPORT.md` (UTF-8 is fine for the report).

## 3. Required per-file pipeline (encoding-safe)

For each in-scope file `NAME.xml`:

1. Decode the UA source to a UTF-8 working copy:
   `iconv -f CP1251 -t UTF-8 "<ukr>\NAME.xml" > "/tmp/ua/NAME.utf8.xml"`
2. Decode the vanilla eng + rus counterparts the same way (for reference):
   `iconv -f CP1251 -t UTF-8 "<eng>\NAME.xml" > "/tmp/eng/NAME.utf8.xml"` (and rus).
3. Read the UTF-8 working copies with the normal tools. Make all edits to the UTF-8 UA copy.
4. Re-encode the edited UTF-8 UA copy back to windows-1251 into the output folder:
   `iconv -f UTF-8 -t CP1251 "/tmp/ua/NAME.utf8.xml" > "<ukr_fixed>\NAME.xml"`
5. **Verify the round-trip:** decode `<ukr_fixed>\NAME.xml` back to UTF-8 and confirm it is
   valid XML, the `<string id>` set is identical to the source, and `%c[...]` / `\n` counts
   match your intended deltas. If iconv reports any unconvertible character, do not ship that
   file — log it under "needs human review" and leave the unmodified copy in place.

(If you prefer, do steps 1+4+5 with a small Python helper using `encoding='cp1251'` /
`encoding='utf-8'` — same effect. Either way, the wire bytes on disk must end up cp1251.)

## 4. What to check and fix

Apply all three categories to every in-scope file. Categories A and C apply to all files;
B applies only to weapon/addon description strings.

### A. Whitespace / indentation normalization (mechanical, low-risk — just do it)

Compare the UA `<text>` content against the vanilla counterpart's shape and clean up:

- **Leading indent inside `<text>`:** the UA strings frequently open with a literal `\n ` or
  `\n␠␠␠` (newline + spaces) that vanilla does not have. This renders as an indented/blank
  first line in-game. Remove a leading `\n`+spaces unless the vanilla string for the same id
  also opens with `\n`.
- **Trailing whitespace before every `\n` token** inside the text (e.g. `…слова\n   ` →
  `…слова\n`). Strip spaces/tabs that sit immediately before a `\n` and at the end of each
  physical line.
- **Trailing whitespace on the XML lines themselves**, including `</text> ` (trailing space
  after the tag) and `</string>` lines that carry trailing tabs/spaces.
- **Physical-line indentation:** normalize the leading tabs of `<string>`, `<text>`, and
  continuation lines to match the vanilla file's tab convention (vanilla uses tabs).
- **Blank-line structure between `<string>` blocks:** match vanilla (vanilla typically has one
  blank line between blocks). Do not collapse intentional in-text formatting.

Do **not** delete meaningful content while cleaning whitespace. Only formatting changes here.

### B. Missing "compatible attachments" info (weapon/addon descriptions)

Vanilla weapon `_descr` strings carry a block listing **compatible mountable gear**:

```
%c[ui_gray_2]ATTACHMENTS: \n              (rus: %c[ui_gray_2]НАВЕСНОЕ ОБОРУДОВАНИЕ: \n)
%c[d_purple] • %c[ui_gray_2] <scope/suppressor/GL line>\n
... one bullet per line ...
\n
```

The UA translation **dropped this** for most weapons and substituted manufacturer trivia
(`РОЗРОБЛЕНО:` = country/designer/year) and sometimes `УНІКАЛЬНО:`. ~141 of 200 vanilla
weapon descrs have an ATTACHMENTS block; the UA is missing nearly all of them.

**CRITICAL SEMANTIC DISTINCTION:** some UA strings already contain
`ВБУДОВАНЕ ОБЛАДНАННЯ:` — that means **built-in / pre-installed** equipment on that variant.
It is **NOT** the same as vanilla `ATTACHMENTS` (gear the weapon *can accept*). Never merge
the two, and the presence of `ВБУДОВАНЕ ОБЛАДНАННЯ` does **not** mean the attachments info is
present.

For each UA `_descr` where the vanilla counterpart has an `ATTACHMENTS:` block **and** the UA
string has no equivalent compatibility block:

- **Translate the vanilla bullet list into Ukrainian** (use rus as the meaning source, eng to
  disambiguate) and **append** it as a new block. **Keep** the existing UA prose, `РОЗРОБЛЕНО`,
  `УНІКАЛЬНО`, and any `ВБУДОВАНЕ ОБЛАДНАННЯ` exactly as they are.
- Header: `%c[ui_gray_2]НАВІСНЕ ОБЛАДНАННЯ: \n` (distinct from `ВБУДОВАНЕ ОБЛАДНАННЯ`).
- Bullet format, one per line, mirroring vanilla:
  `%c[d_purple] • %c[ui_gray_2] <translated line>\n`
- Terminate the block with the vanilla `\n` (the `\n \n` paragraph break).
- Translate descriptive words (приціли, глушник, підствольний гранатомет, after modification →
  «після модифікації»). Keep model designations as-is or in their established UA form
  (PSO-1 → ПСО-1, GP-25 → ГП-25, Kobra → «Кобра», EKP/1P29 keep the alphanumeric code). Reuse
  the UA item names already used elsewhere in the UA file set for consistency where you can.

**Worked example (AK-74):**

Vanilla eng block:
```
%c[ui_gray_2]ATTACHMENTS: \n
%c[d_purple] • %c[ui_gray_2] GP-25 grenade launcher (after modification)\n
%c[d_purple] • %c[ui_gray_2] EKP-8-02 Kobra, 1P29, PSO-1 scopes\n
%c[d_purple] • %c[ui_gray_2] TGP-A suppressor\n \n
```
Append to the UA `st_wpn_ak74_descr` (after its existing РОЗРОБЛЕНО line):
```
%c[ui_gray_2]НАВІСНЕ ОБЛАДНАННЯ: \n
%c[d_purple] • %c[ui_gray_2] підствольний гранатомет ГП-25 (після модифікації)\n
%c[d_purple] • %c[ui_gray_2] приціли EKP-8-02 «Кобра», 1П29, ПСО-1\n
%c[d_purple] • %c[ui_gray_2] глушник ТГП-А\n \n
```

The same applies to attachment-item descriptions in `st_items_weapons_addons.xml` /
`st_items_attachments.xml` where vanilla lists weapon compatibility and the UA omits it.

### C. Translation errors (report; fix only when unambiguous)

Cross-check each UA string against the rus (primary) and eng (secondary) meaning:

- **Untranslated leftovers:** Russian or English prose left in a UA string that should be
  Ukrainian (ignore proper nouns, model codes, and deliberate `країна 404`-style choices).
- **Mistranslations / wrong term / clear typos** that change meaning.
- **Broken markup:** malformed `%c[...]`, missing/extra/garbled `\n`, unbalanced
  `<text>/</text>`, stray characters.
- **Placeholder mismatch:** vanilla has `%s`/`%d`/`$$` that the UA dropped or added.

Fix **unambiguous** errors (broken markup, dropped placeholders, obvious untranslated
leftovers, clear typos) directly. For anything requiring judgment (stylistic mistranslation,
ambiguous term), **do not rewrite** — log it under "needs human review" with the id, the UA
text, and the rus/eng reference.

## 5. Report format (`_REVIEW_REPORT.md`)

```
# UA localization review — <N> files processed

## Summary
- Files changed: X / 137
- Whitespace/indent fixes: N strings across M files
- Attachments blocks appended: N strings
- Translation errors fixed: N
- Needs human review: N

## Per file
### st_items_weapons.xml
- whitespace: <count> strings normalized
- attachments appended: st_wpn_ak74_descr, st_wpn_abakan_descr, … (<count>)
- fixed: st_wpn_xxx_descr — dropped %s placeholder restored
- REVIEW: st_wpn_yyy_descr — UA prose contradicts rus meaning: "<ua>" vs "<rus>"
...

## Needs human review (consolidated)
- file :: id :: issue :: UA text :: rus/eng reference
```

Be specific and use `id`s so each finding is actionable. Distinguish auto-applied fixes from
items left for human review. At the end, confirm `ukr_fixed\` contains all 137 files and that
each one round-trips cleanly back to windows-1251.
