@{
    # One entry per published page. Sections are emitted in the order listed,
    # once per language; a bilingual page joins its language blocks with <hr><hr>.
    # Section ids resolve against content.<lang>.html.

    'page-mod' = @{
        Target   = 'https://www.moddb.com/mods/xrrazom-stalker-anomaly-co-op'
        Note     = 'Mod profile description. Setup lives on page-file.'
        Langs    = @('en', 'uk')
        # No #changelog: the mod profile renders its own Articles block right
        # below the description, so a link list here would duplicate it.
        Sections = @(
            'header-mod', 'about', 'features', 'synced', 'compat', 'issues',
            'req-full', 'how', 'credits', 'feedback'
        )
    }

    'page-file' = @{
        Target   = 'https://www.moddb.com/mods/xrrazom-stalker-anomaly-co-op/downloads/xrrazom-stalker-anomaly-co-op-10'
        Note     = 'Full Bundle download. Setup guide only; the rest is on page-mod.'
        Langs    = @('en', 'uk')
        Sections = @(
            'header-file', 'install', 'hosting', 'joining', 'settings', 'feedback'
        )
    }

    'page-slim' = @{
        Target   = 'https://www.moddb.com/mods/stalker-anomaly/addons/xrrazom-stalker-anomaly-co-op-full-bundle-12'
        Note     = 'Slim addon. Everything in one post, English only.'
        Langs    = @('en')
        Sections = @(
            'header-slim', 'about', 'features', 'install', 'hosting', 'joining',
            'settings', 'synced', 'compat', 'issues', 'req-slim', 'how',
            'credits', 'feedback', 'changelog'
        )
    }
}
