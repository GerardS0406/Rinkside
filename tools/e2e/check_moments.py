"""Verify the installed Moments a client will load. Save the resulting inventory as JSON.

Catch a missing season, overwritten classic, ID collisions, bad EB offsets/deflate
streams, mismatched teams, clocks, scores, locks, invalid lineups and stale UI.
"""
import argparse
import json
from pathlib import Path
import re
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'content'))
import ui_patch
import xpr2


def read_archive(path):
    raw = path.read_bytes()
    assert raw[:4] == b'EB\x00\x03' and int.from_bytes(raw[24:32], 'big') == len(raw)
    chunks = {}
    for i in range(11):
        block, size, expected = struct.unpack_from('>III', raw, 48 + 16*i)
        name = raw[242+31*i:273+31*i].split(b'\0')[0].decode()
        data = raw[16*block:16*block+size]
        assert data[:8] == b'chunkzip' and len(data) == size
        assert struct.unpack_from('>I', data, 40)[0] == size - 48
        payload = zlib.decompress(data[48:], -15)
        assert len(payload) == expected == struct.unpack_from('>I', data, 12)[0]
        chunks[name] = json.loads(payload)
    assert len(chunks) == 11
    return chunks


def check(game):
    stock, mods = game / '_compiled', game / '_mods'
    manifest = 'scenario/scenario_manifest.json'
    seasons = json.loads((mods / manifest).read_bytes())
    rewards = [100, 200, 350, 500]
    classics = json.loads((stock / manifest).read_bytes())['season0']
    for row in classics:
        row['hutcoins'] = rewards
    assert seasons['season0'] == classics
    ids = {s['id'] for s in seasons['season0']}
    assert len(ids) == 52 and len(seasons['season1']) >= 8
    for row in seasons['season0']:
        path = f"scenario/scenario_{row['id']}.big"
        lock = row['lockedplayerindex']
        # Only the rewards and skater line-change rule may differ from the disc.
        original = read_archive(stock / path)
        original['scenario_set.json']['rewards']['hutcoins'] = rewards
        if 0 <= lock < 18:
            attrs = original['scenario_gameattributes.json']
            assert attrs['isbeapro'] == 1 and attrs['beaproindex'] == 20*row['userside']+lock
            original['scenario_gamerules.json']['rules']['beaprobehaviour'] = 0
        assert read_archive(mods / path) == original, f'Unexpected classic changes in {path}'
    hub = 'fe/ion/game/screens/scenariomode/scenariomodehub.big'
    before, after = [(root / hub).read_bytes() for root in (stock, mods)]
    assert ui_patch.entry_data(before, '2') == ui_patch.entry_data(after, '2')
    # Check the photo separately so a year-only change cannot pass.
    old, new = [xpr2.Texture(ui_patch.entry_data(raw, '4')).linear() for raw in (before, after)]
    stride = 512 // 4 * 16  # bytes per BC3 block row
    assert old[:8*stride] == new[:8*stride]  # top of the frame and shield
    assert old[8*stride:18*stride] != new[8*stride:18*stride]  # dates
    for y in range(24, 100):
        start = y*stride + 9*16
        assert old[start:start+89*16] != new[start:start+89*16]  # full photo width
    assert ui_patch.entry_data(after, '0')[0xaac] == 0x99
    inventory = []
    for row in seasons['season1']:
        i = row['id']
        assert i not in ids
        ids.add(i)
        chunks = read_archive(mods / f'scenario/scenario_{i}.big')
        info, misc = chunks['scenario_set.json'], chunks['scenario_misc.json']
        assert (info['groupid'], info['scenarioid']) == (1, i)
        assert all(info[k] == row[k] for k in ('orderid', 'title', 'description'))
        assert info['rewards']['hutcoins'] == row['hutcoins'] == rewards
        assert misc['startperiod'] == 2 and 0 < misc['secondsremaininginperiod'] <= 1200
        control = info['gamecontroller']
        lock, side = row['lockedplayerindex'], row['userside']
        assert (control['lockedplayerindex'], control['teamside']) == (lock, side)
        attrs = chunks['scenario_gameattributes.json']
        rules = chunks['scenario_gamerules.json']['rules']
        assert attrs['isbeapro'] == int(lock >= 0), f'Moment {i} has inconsistent player lock'
        assert attrs['beaproindex'] == (20*side+lock if lock >= 0 else -1)
        assert rules['beaprobehaviour'] == int(lock == 18), f'Moment {i} has incorrect Be a Pro behaviour'
        teams, scores = [], []
        for key in ('home', 'away'):
            team = chunks[f'scenario_gameteam_{key}.json']
            general = team['gameteamgeneralinfo']
            assert general['teamattributes']['id'] == info['objectives'][key+'id'] == row[key+'teamid']
            teams.append(general['abbrname'])
            assert len({p['commonattributes']['id'] for p in team['players']}) == 20
            for lines in (team['defaultlines'], team['currentlines']):
                assert lines['goalies'] == [18, 19]
                even = [p for unit in ('forwardlines', 'defencelines') for line in lines[unit].values() for p in line]
                assert sorted(even) == list(range(18))
            stats = chunks[f'scenario_gamestats_{key}.json']
            totals = stats['gameteamstats']['gameteamstat']
            scores.append(totals['score'])
            assert totals['score'] == sum(p['goalsscored'] for p in stats['gameguystats'])
            assert totals['score'] == sum(totals[p+'periodscore'] for p in ('1st', '2nd', '3rd'))
            if key == ('home', 'away')[side]:
                player = team['players'][lock]['lastname'] if lock >= 0 else 'team'
        assert sum(scores) == len(chunks['scenario_eventhistory.json']['goals'])
        inventory.append(dict(id=i, title=row['title']['english'], home=teams[0], away=teams[1],
                              home_away_score=scores, seconds=misc['secondsremaininginperiod'],
                              play=teams[side], control=player, beaprobehaviour=rules['beaprobehaviour']))
    return inventory


def check_shifts(log):
    """Verify a skater returns after each sim in a single Moment playthrough."""
    before, *shifts = log.read_text(errors='replace').split('SimIntervention::Constructor')
    overlays = re.findall(r'BAP PRO FATIGUE OVERLAY : array (?:Offense|Defense),[^,\n]+,', before)
    if not shifts or not overlays:
        raise ValueError(f'{log}: expected a locked skater and a bench simulation')
    fatigue = overlays[-1]
    quick = 0
    for i, shift in enumerate(shifts, 1):
        quick += 'mQuickSim = true' in shift
        for marker in ('SimIntervention::_OnSimGameComplete',
                       'SimIntervention::_OnSimReturnToGamePlay', fatigue):
            _, found, shift = shift.partition(marker)
            if not found:
                raise ValueError(f'{log}: shift {i} missing {marker}')
    if not quick:
        raise ValueError(f'{log}: expected at least one Sim To Next Shift')
    print(f"{fatigue.split(',')[1]} returned after {len(shifts)} simulations ({quick} quick)", file=sys.stderr)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('--shift-log', type=Path, action='append', default=[],
                        help='NHL_APT_TRACE log from one skater Moment, repeat for additional games')
    args = parser.parse_args()
    for log in args.shift_log:
        check_shifts(log)
    print(json.dumps(check(args.game), indent=2))
