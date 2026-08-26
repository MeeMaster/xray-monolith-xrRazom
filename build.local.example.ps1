<#
    Template for build.local.ps1 - copy it to that name (gitignored) and edit.

    Nothing here is required. A fresh clone compiles, packs and cuts a release
    with no local config at all; this file only exists for things that cannot be
    derived from the repo: where YOUR game installs live, and where you keep the
    bulk inputs if not beside the checkout.

    It is dot-sourced by Initialize-XrrBuild after the defaults are set, so
    declare only what differs on this machine.
#>

# ── Deploy targets ───────────────────────────────────────────────────────────
# Only needed if you deploy to local test installs. Leave this file without the
# variable (or without the file entirely) and the build simply never deploys -
# release.ps1 does not use deploy targets at all.
#
#   Name     what you pass to -To, and the label in progress output
#   Root     install root: the folder containing bin\, gamedata\ and db\
#   Default  $true  = deployed to whenever -To is omitted
#            $false = opt-in only, i.e. "-To remote". Use this for anything slow
#                     or intermittent, such as an SMB share on another machine.
#
# Add a row per install. Two peers, three peers, none - the list is the list, so
# an extra install is a line here rather than something hand-managed that drifts
# silently out of date.

# $XrrDeployTargets = @(
#     @{ Name = 'host';   Root = 'D:\Games\Anomaly xrRazom';               Default = $true  }
#     @{ Name = 'peer';   Root = 'D:\Games\Anomaly xrRazom Peer';          Default = $true  }
#     @{ Name = 'peer2';  Root = 'D:\Games\Anomaly xrRazom Peer - Copy';   Default = $false }
#     @{ Name = 'remote'; Root = '\\192.168.88.210\d\Anomaly xrRazom Peer'; Default = $false }
# )

# ── GAMMA environments (build_gamma.ps1 -To) ─────────────────────────────────
# Only needed if you run the GAMMA test environment. Same shape and same Default
# rule as the deploy targets above, so a second machine is a row rather than its
# own switch.
#
#   Mo2   Mod Organizer root (contains mods\ and profiles\)
#   Game  MO2's gamePath, i.e. what ModOrganizer.ini points at

# $XrrGammaEnvs = @(
#     @{ Name = 'host';   Mo2 = 'D:\GAMMA';                 Game = 'D:\Anomaly';                 Default = $true  }
#     @{ Name = 'remote'; Mo2 = '\192.168.88.210\d\GAMMA'; Game = '\192.168.88.210\d\Anomaly'; Default = $false }
# )

# Where the flattened, MO2-less peer install is materialised. Must be on the same
# volume as the MO2 root — the flatten is hardlinks, which cannot cross volumes.
# $XrrGammaPeerRoot = 'D:\Games\Anomaly GAMMA Peer'

# MO2 profile whose modlist drives registration and the flatten.
# $XrrGammaProfile = 'G.A.M.M.A'

# ── Bulk build inputs ────────────────────────────────────────────────────────
# Default to the checkout. Both are gitignored and large (~1 GB together), so a
# second worktree points them back at the main checkout rather than duplicating
# them - release.ps1 generates exactly that when it creates the MT worktree.

# $ThirdPartyMods = 'D:\xray-monolith-xrRazom\3rd party mods'
# $XrrBinDir      = 'D:\xray-monolith-xrRazom\xrRazom\bin'

# Packed db0s are cached here and reused until their sources change. Shared by
# every worktree; point several checkouts at one path to share the cache.
# $Db0Cache = 'D:\xray-monolith-xrRazom\_build\_db'

# ── Other checkouts ──────────────────────────────────────────────────────────
# The multi-threaded worktree release.ps1 builds the MT exes from. Created on
# demand if absent; defaults to a sibling of this checkout.

# $MtRoot   = 'D:\xray-monolith-xrRazom-mt'
# $MtBranch = 'develop-mt'

# ── Toolchain ────────────────────────────────────────────────────────────────
# Empty means auto-discover via vswhere, then the usual VS 2022 install paths.
# Pin it only if discovery picks the wrong one.

# $MSBuildPath = 'D:\Programs\VS2022BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe'
