"""The texts of the spectating front end (src/spectate_ui_assets.inc, docs/spectate-ui.md).

The patched movies ask the game's localizer for these keys (ltxt, the menus' item names,
popup messages). tools/roster_default.py writes them into every text database
(<game>/_mods/fe/loc/nhl_*.db) with the menu patches' other texts. Only English exists:
every language gets the English text. A text needing a byte the file's Huffman tree
cannot encode is left out of that file (the key then shows), as rinkside_texts does.
"""

# <0> is the game's own placeholder (gEaso.formatString).
TEXTS = {
    # Game browser: the status column of a match in progress, the A legend.
    "RS_GB_LIVE": "In Progress",
    "RS_GB_LIVE_WATCHING": "In Progress - <0> Watching",
    "RS_SPECTATE": "Spectate",
    # The tag under the scorebug while spectating, and its controls line.
    "RS_SPECTATING": "SPECTATING",
    "RS_SPEC_LIVE": "LIVE",
    "RS_SPEC_CATCHUP": "Catching up...",
    "RS_SPEC_LEGEND": "LB/RB  Camera     Y  Next Player     START  Menu",
    # Spectator pause menu.
    "RS_CAMERA": "Camera",
    "RS_CAM_BROADCAST": "Broadcast",
    "RS_CAM_PUCK": "Follow Puck",
    "RS_CAM_PLAYER": "Follow Player",
    "RS_NEXT_PLAYER": "Next Player",
    "RS_PREV_PLAYER": "Previous Player",
    "RS_STOP_SPECTATING": "Stop Spectating",
    "RS_STOP_SPECTATING_CONFIRM": "Stop spectating this match and return to the menus?",
    # Joining the match from the spectator's pause menu (src/online/seat_request.cpp): the
    # positions are RS_SEAT_<i>, i = team * 6 + (G LD RD LW C RW), team 0 home.
    "RS_JOIN_MATCH": "Join Match",
    "RS_JOIN_CANCEL": "Cancel Join",
    **{f"RS_SEAT_{t * 6 + i}": f"{side} {pos}"
       for t, side in enumerate(("Home", "Away"))
       for i, pos in enumerate(("Goalie", "Left Defense", "Right Defense", "Left Wing", "Center", "Right Wing"))},
    # The controls line under the tag (RS_LEGEND_<n>, src/spectate_ui_assets.h SpectateState::legend;
    # <0> a position). The host reads these buttons itself (src/online/observer_camera.cpp).
    "RS_LEGEND_0": "LB/RB  Camera     Y  Next Player",
    "RS_LEGEND_1": "LB/RB  Camera     Y  Next Player     BACK  Join Match",
    "RS_LEGEND_2": "Join as  < <0> >     A  Confirm     B  Cancel",
    "RS_LEGEND_3": "Asking for <0>...     BACK  Cancel",
    "RS_LEGEND_4": "<0>: you join at the next faceoff     BACK  Cancel",
    "RS_LEGEND_5": "Joining as <0>...",
    "RS_LEGEND_6": "That position is no longer open     BACK  Join Match",
    # Players' pause menu.
    "RS_N_WATCHING": "<0> Watching",
    # The website's Watch button.
    "RS_JOINING_SPECTATE": "Joining match to spectate...",
    "RS_SPECTATE_FAILED": "The match could not be joined. It may have ended, or it does not allow spectators.",
}


def spectate_texts(text):
    """Adds the missing TEXTS to `text` (a loc.LocFile). The number of texts added."""
    codes = text._codes(text.tree)
    added = 0
    for key, value in TEXTS.items():
        if text.get(key) or not all(c in codes for c in (key + value).encode("utf-8")):
            continue
        text.set(key, value)
        added += 1
    return added
