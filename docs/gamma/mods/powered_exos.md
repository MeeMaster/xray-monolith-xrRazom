# Mod notes — Powered Exos: recipe books outside the encyclopedia

`47- Powered Exos - arti` adds three recipe books, `recipe_exo_1..3` (`items_recipes_exo.ltx`),
and registers their workshop recipes through `workshop_autoinject.add_new_recipe`
(`exo_loot.script`). The live `workshop_autoinject.script` is the copy in
`G.A.M.M.A. Arti Recipes Overhaul`, which outranks both Hideout Furniture copies.

## The mechanism

Reading a book runs `workshop_autoinject`'s replacement of `item_recipe.func_recipe`. It raises
`actor_on_interaction("notes", sec)`, releases the book and sets `known_recipe[sec]`, a module
local saved in m_data. `ListRecipes` shows a recipe when
`is_unlocked_note("encyclopedia__notes_" .. sec) or known_recipe[sec]`.

Vanilla books and Milspec PDA's book map their section to a note in
`[encyclopedia_interactivity__notes]`, so the interaction reaches `unlock_note`, which
`xrr_patch_encyclopedia.script` shares. Powered Exos ships no such row: the interaction unlocks
nothing and the read lives only in that player's `known_recipe`. In co-op an exo recipe stayed
with whoever read it, and a peer lost it on rejoin. Every other recipe book in the GAMMA set has
a note.

## Our patch

`xrRazom/gamedata/configs/plugins/mod_encyclopedia_interactivity_xrr_powered_exos.ltx` maps each
book to `encyclopedia__notes_recipe_exo_N`. A read now calls `unlock_note`, which the encyclopedia
patch announces through the host; on every machine the note makes `is_unlocked_note` true, so the
workshop lists the recipe.

The notes are deliberately not registered in any `[encyclopedia]` category. `unlock_note` does
not require it, and `set_article` finds no category and does nothing. Registering them would add
three permanently locked entries, titled with the raw key, to every non-GAMMA install, since
xrRazom's configs deploy everywhere. Without the mod the row is inert: no item raises it.

Because the notes are in no category, `xrr_collect_encyclopedia` also walks the
`[encyclopedia_interactivity__notes]` values, so a late-joining peer receives them in the join
bulk.

Side effects in GAMMA, solo included: reading an exo book plays the PDA-note notification and
counts toward the notes statistic, with no article to open. Books read before the patch remain
in `known_recipe` only.

Verified in-game.
