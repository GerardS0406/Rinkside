"""Build NHL Moments Live's second season from the local game and modern roster.

python tools/content/moments.py --game <game> --puckpeak <puckpeak checkout>
Requires Pillow with DDS/DXT5 output, the extracted game and its installed roster.
"""
import argparse
from copy import deepcopy
from dataclasses import dataclass
import io
import json
from pathlib import Path
import re
import struct
import sys
import zlib

import art_x360
import gmc_template
import ui_patch
import xpr2


HUT_COINS = [100, 200, 350, 500]


@dataclass(frozen=True)
class Moment:
    id: int  # stable completion key, independent of display order
    home: int  # disc scenario supplying the home uniforms and arena
    away: int  # disc scenario supplying the away uniforms
    side: int  # 0 home, 1 away
    seconds: int  # left in the third
    title: str
    story: str
    goals: tuple  # period, elapsed time and scorer, home then away
    lock: str = ''


MOMENTS = (
    Moment(204, 140, 138, 0, 180, 'Double Hintz',
           'Oct 22, 2026. With the Dallas net empty, Roope Hintz tied the game with two minutes left. '
           'He beat Winnipeg again in overtime. Down 2-1 with 3:00 to play, take the Stars to victory. '
           'When will you pull your goalie?',
           (('2 1:17 Johnston',), ('2 10:50 Vilardi', '2 12:38 Connor'))),
    Moment(205, 140, 130, 0, 1200, 'One Is Enough',
           'Nov 22, 2026. Pittsburgh outshot Dallas 14-5 in the third, but Jake Oettinger made all 14 saves. '
           'Play the final period in goal for the Stars. Protect a 1-0 lead and finish the shutout.',
           (('2 12:44 Kiviranta',), ()), 'Oettinger'),
    Moment(206, 162, 165, 1, 90, 'Fifty-One Seconds',
           'Nov 28, 2026. A loose puck in the crease cost Toronto the lead with 51 seconds left. '
           'Pittsburgh went on to win in overtime. Take the Leafs with 1:30 remaining and a 2-1 lead. '
           'Can you close it out on the road?',
           (('1 18:56 Letang',), ('2 3:00 Tavares', '3 6:18 Raddysh'))),
    Moment(207, 153, 188, 0, 1200, 'Follow the Rebound',
           'Dec 1, 2026. Connor McDavid needed just 37 seconds of the third period to erase Buffalo’s lead. '
           'Edmonton won in a shootout. Start the third down 2-1 as McDavid. Score a goal and win the game.',
           (('2 18:55 Draisaitl',), ('1 15:31 Doan', '2 4:02 Norris')), 'McDavid'),
    Moment(208, 131, 135, 1, 300, 'Seventh Heaven',
           'Dec 5, 2026. The Rangers were less than three minutes from ending Colorado’s winning streak. '
           'T.J. Hughes tied it and Nazem Kadri won it in overtime. Play the last 5:00 as the Avalanche. '
           'Come back from 3-2 down to make it seven wins in a row.',
           (('2 9:31 Cuylle', '2 10:58 Miller', '2 16:25 Cuylle'), ('1 16:08 Burns', '2 15:49 Lehkonen'))),
    Moment(209, 165, 174, 1, 1200, 'Break the Streak',
           'Dec 15, 2026. New Jersey had won ten straight and led 2-0 after two periods. '
           'Three unanswered Rangers goals ended the run, the last with just 13 seconds left. '
           'Take New York into the third and pull off the comeback.',
           (('1 5:11 Chisholm', '1 6:12 Gritsyuk'), ())),
    Moment(210, 170, 122, 0, 75, 'Four in Overtime',
           'Dec 18, 2026. Tage Thompson tipped in the equalizer with under a minute left. '
           'Zach Benson struck 13 seconds into overtime for Buffalo’s fourth straight OT win. '
           'Montreal leads 3-2 with 1:15 left. Tie it up and win as the Sabres.',
           (('2 17:40 Quinn', '3 10:29 Metsa'), ('2 1:08 Suzuki', '2 4:24 Caufield', '3 8:01 Kapanen'))),
    Moment(211, 130, 140, 0, 600, 'Beat the Clock',
           'Dec 31, 2026. Detroit erased a 3-0 deficit before William Carrier scored as the net came loose. '
           'A video review gave Carolina the go-ahead goal. Rewind to 10:00 left, tied 3-3. '
           'Give the Red Wings a different ending on New Year’s Eve.',
           (('1 16:57 Seider', '2 4:40 Johansson', '3 2:28 Kolesar'),
            ('1 6:51 Slavin', '1 12:05 Stankoven', '1 13:24 Martinook'))),
)

HUB = 'fe/ion/game/screens/scenariomode/scenariomodehub.big'
MANIFEST = 'scenario/scenario_manifest.json'
SIDES = ('home', 'away')


def unpack(raw):
    # Scenario archives are EB v3, not the front end's BIGF. Each of their
    # eleven JSON files fits one chunkzip block (128 KiB of raw deflate).
    if raw[:8] != b'EB\0\x03\0\0\0\x0b' or raw[20:22] != b'\x1f\x02':
        raise ValueError('Unexpected scenario archive')
    result = {}
    for i in range(11):
        name = raw[242+31*i:273+31*i].split(b'\0')[0].decode()
        block, size, expected = struct.unpack_from('>III', raw, 48+16*i)
        entry = raw[16*block:16*block+size]
        if entry[:8] != b'chunkzip' or struct.unpack_from('>I', entry, 20)[0] != 1:
            raise ValueError(f'Unsupported compression for {name}')
        data = zlib.decompress(entry[48:], -15)
        if len(data) != expected:
            raise ValueError(f'Incomplete {name}')
        result[name[9:-5]] = json.loads(data)
    return result


def encode(value):
    return json.dumps(value, separators=(',', ':'), allow_nan=False).encode()


def pack(template, files):
    # Keep filename hashes, directory, compression tags and entry order.
    out = bytearray(template[:608])
    for i, (key, value) in enumerate(files.items()):
        raw = encode(value)
        if len(raw) > 131072:
            raise ValueError(f'{key} exceeds one scenario block')
        encoder = zlib.compressobj(level=9, wbits=-15)
        data = encoder.compress(raw) + encoder.flush()
        header = struct.pack('>8s10I', b'chunkzip', 2, len(raw), 131072, 1, 16, 0, 0, 0, len(data), 1)
        struct.pack_into('>III', out, 48+16*i, len(out)//16, len(header)+len(data), len(raw))
        out.extend(header + data)
        out.extend(bytes(-len(out) % 16))
    struct.pack_into('>Q', out, 24, len(out))
    return bytes(out)


# Scenario player IDs in lines are local indices, 0-17 for skaters, 18-19 for goalies.
# Event and Be a Pro IDs instead count both teams, home first.
LINES = {
    'forwardlines': ('l', 4, 'lw c rw'), 'defencelines': ('l', 3, 'ld rd'),
    'pp5lines': ('pp', 2, 'lw c rw ld rd'), 'pp4lines': ('pp4_', 2, 'lw c ld rd'),
    'pk4lines': ('pk4_', 2, 'lw c ld rd'), 'pk3lines': ('pk3_', 2, 'c ld rd'),
    'ot4lines': ('ot_', 3, 'lw c ld rd'), 'ot3lines': ('ot_', 3, 'c ld rd'),
}
RATING = dict(aggressiveness='aggression', slapshotaccuracy='slapaccuracy', wristshotaccuracy='wristaccuracy',
              stickhigh='ssh', sticklow='ssl', glovehigh='gsh', glovelow='gsl', fivehole='5hole', recover='shotrecover')


class Roster:
    def __init__(self, game):
        db = game / '_mods/db'
        meta = db / 'nhlng-meta.xml'
        tables = gmc_template.load(db / 'nhlng.db', meta if meta.exists() else game / '_compiled/db/nhlng-meta.xml',
                                   live_only=True)
        self.rows = tables['exhibitionrostertable']
        self.ids = {p['index']: p['playerid'] for p in tables['exhibitionplayers']}
        self.data = {key: {p['game_id']: p for p in tables['exhibition'+key]}
                     for key in ('playerbiotable', 'skaterai', 'goalieai', 'skaterequipment', 'goalieequipment')}

    def player(self, target, row, goalie):
        pid = self.ids[row['playerindex']]
        bio = self.data['playerbiotable'][pid]
        prefix = 'goalie' if goalie else 'skater'
        ratings = self.data[prefix+'ai'][pid]
        gear = self.data[prefix+'equipment'][pid]
        target.update(firstname=bio['firstname'].upper(), lastname=bio['lastname'].upper(),
                      nickname='', origincity=bio['birthplace'])
        common = target['commonattributes']
        common.update(id=pid, art=bio['artid'], audio=bio['audioid'], feportrait=bio['artid'],
                      headgeometryid=bio['headid'], headtextureid=bio['headid'], skintone=bio['skincolor'],
                      eyecolor=bio['eyecolorcode'], postype=bio['position'], jerseynum=row['jersey'],
                      jerseynuminorg=bio['jersey'], draftyear=bio['draftyear'], draftteam=bio['draftteam'],
                      draftposition=bio['draftposition'], draftround=bio['draftround'])
        for key in ('skaterai', 'goalieai'):
            target[key].update(height=bio['height']+54, pounds=bio['weight']+120)
        ai = target[prefix+'ai']
        for key in ai:
            field = 'c_' + RATING.get(key, key)
            if field in ratings and key != 'potential':
                ai[key] = ratings[field]
        ai['style'] = ratings['playerstyle']
        gear_keys = {'pantstype': 'pantstypecode', 'stickbrand': 'stick', 'keepcustomcoloursiftraded': 'keepcustomiftraded',
                     'showcustomcolours': 'showcustomcolors'}
        attrs = target[prefix+'attributes']
        for key in attrs:
            field = gear_keys.get(key, re.sub(r'(color)([rgb])$', r'\1_\2', key))
            if field in gear:
                attrs[key] = gear[field]
        if goalie:
            ai['glovehand'] = bio['handedness']
        else:
            ai.update(hand=bio['handedness'], odbias=ratings['off_defbias'], passcarry=ratings['pass_carrybias'],
                      shootpass=ratings['shoot_passbias'])
            attrs.update(iscaptain=int(row['captain'] == 1), isassistant=int(row['captain'] == 2))
        target['playertraits'][prefix+'trait'] = [ratings[f'trait{i}'] for i in range(32)]

    def populate(self, team, scorers):
        tid = team['gameteamgeneralinfo']['teamattributes']['id']
        rows = [p for p in self.rows if p['team'] == tid]
        slots = {s: next((p for p in rows if p[s]), None) for s in gmc_template.LINE_SLOTS}
        order = gmc_template.LINE_SLOTS[2:20] + ['g1', 'g2']
        if not all(slots.values()) or len({slots[s]['playerindex'] for s in order}) != 20:
            raise ValueError(f'Incomplete lineup for team {tid}')
        index = {slots[s]['playerindex']: i for i, s in enumerate(order)}
        local = {key: index[row['playerindex']] for key, row in slots.items()}
        # A scorer can be scratched in a newer roster (e.g. Oliver Kapanen).
        # Dress him in place of a depth player at the same position.
        def bio(row):
            return self.data['playerbiotable'][self.ids[row['playerindex']]]

        required = {goal.split()[-1].upper() for goal in scorers}
        dressed = [slots[s] for s in order]
        for name in sorted(required - {bio(p)['lastname'].upper() for p in dressed}):
            subs = [p for p in rows if bio(p)['lastname'].upper() == name]
            if len(subs) != 1:
                raise ValueError(f'Missing or ambiguous scorer {name} on team {tid}')
            candidates = [i for i, p in enumerate(dressed) if bio(p)['position'] == bio(subs[0])['position']
                          and bio(p)['lastname'].upper() not in required and not p['captain']]
            if not candidates:
                raise ValueError(f'No lineup slot for {name} on team {tid}')
            dressed[candidates[-1]] = subs[0]
        for i, row in enumerate(dressed):
            self.player(team['players'][i], row, i >= 18)
        lines = team['defaultlines']
        for key, (prefix, count, roles) in LINES.items():
            for n in range(1, count+1):
                lines[key][f'line{n}'] = [local[f'{prefix}{n}{role}'] for role in roles.split()]
        lines.update(goalies=[18, 19], xattackers=[local['x1'], local['x2']],
                     shootout=[local[f's{i}'] for i in range(1, 6)])
        team['currentlines'] = deepcopy(lines)
        return tid


def player_index(files, side, name):
    players = files['gameteam_'+SIDES[side]]['players']
    matches = [i for i, p in enumerate(players) if p['lastname'] == name.upper()]
    if len(matches) != 1:
        raise ValueError(f'Expected one {name} in {SIDES[side]} lineup')
    return matches[0]


def scoreboard(files, moment):
    # Do not carry the template's 2014 hits, injuries, penalties or scoring
    # into a different game. Only seed the scoring plays before the faceoff.
    example = files['eventhistory']['goals'][0]
    # The guest stops parsing the archive on an empty event array.
    scored = []
    for side, goals in enumerate(moment.goals):
        stats = files['gamestats_'+SIDES[side]]
        totals = stats['gameteamstats']['gameteamstat']
        for rec in [totals] + stats['gameguystats']:
            for key in rec:
                if key not in ('lastgoalplyrid', 'injurycoachdecision'):
                    rec[key] = 0
        totals.update(score=len(goals), goalsagainst=len(moment.goals[1-side]), totalshots=len(goals))
        for goal in goals:
            number, clock, scorer = goal.split()
            period = int(number)-1
            minutes, seconds = map(int, clock.split(':'))
            elapsed = minutes*60 + seconds
            if not 0 <= elapsed < 1200 or period*1200 + elapsed >= 3600-moment.seconds:
                raise ValueError(f'Goal after scenario starts: {goal}')
            index = player_index(files, side, scorer)
            player = stats['gameguystats'][index]
            player['goalsscored'] += 1
            player['shots'] += 1
            player[('goalsfirstperiod', 'goalssecondperiod', 'goalsthirdperiod')[period]] += 1
            key = ('1st', '2nd', '3rd')[period] + 'period'
            totals[key+'score'] += 1
            totals[key+'shots'] += 1
            scored.append(dict(example, period=period, gameclock=elapsed, scorerid=20*side+index,
                               goalieid=20*(1-side)+18, assistid1=-1, assistid2=-1))
    scored.sort(key=lambda g: (g['period'], g['gameclock']))
    files['eventhistory'] = {'goals': scored}


def scenario(source, roster, moment):
    template = (source / 'scenario_122.big').read_bytes()
    files = unpack(template)
    home = unpack((source / f'scenario_{moment.home}.big').read_bytes())
    away = unpack((source / f'scenario_{moment.away}.big').read_bytes())
    files.update(gamearena=home['gamearena'], gameteam_home=home['gameteam_home'], gameteam_away=away['gameteam_away'])
    home_id = roster.populate(files['gameteam_home'], moment.goals[0])
    away_id = roster.populate(files['gameteam_away'], moment.goals[1])
    scoreboard(files, moment)
    info = files['set']
    info.update(groupid=1, scenarioid=moment.id, orderid=1000-moment.id,
                title=dict.fromkeys(info['title'], moment.title), description=dict.fromkeys(info['description'], moment.story))
    info['rewards']['hutcoins'] = HUT_COINS
    objective = info['objectives']
    objective.update(homeid=home_id, awayid=away_id)
    lock = -1
    if moment.lock:
        lock = player_index(files, moment.side, moment.lock)
        if lock == 19:
            raise ValueError(f'{moment.lock} must be the starting goalie')
        player_id = 20*moment.side+lock
        files['gameattributes'].update(isbeapro=1, beaproindex=player_id)
        if lock == 18:
            objective['type'] = 2  # goalie shutout
        else:
            objective['playerstats'][0].update(id=player_id, goals=1)
    # Let locked skaters change lines. Keep the starting goalie in net.
    files['gamerules']['rules']['beaprobehaviour'] = int(lock == 18)
    info['gamecontroller'].update(teamside=moment.side, lockedplayerindex=lock)
    files['misc'].update(startperiod=2, secondsremaininginperiod=moment.seconds, faceoffloclength=2,
                         faceofflocwidth=1, scriptid=4 if lock == 18 else 1)
    row = {k: info[k] for k in ('orderid', 'scenariotype', 'title', 'description', 'scenarioversion',
                                'toolmajorversion', 'toolminorversion')}
    row.update(id=moment.id, hometeamid=home_id, awayteamid=away_id, userside=moment.side,
               lockedplayerindex=lock, hutcoins=info['rewards']['hutcoins'])
    return row, pack(template, files)


def hub(raw):
    # Drop the Y action and skip the matching first help item. Both APT jumps
    # use a big-endian displacement from the end of the aligned operand.
    actions = bytearray(ui_patch.entry_data(raw, '0'))
    if (actions[0x9a4:0x9b4].hex() != 'b900b902af3eaf43669d0000000000a0' or
            actions[0xaac:0xad0].hex() != 'a254a243a255a256b50243a254a242a255a257b50243a254a241a255a258b50243b50342'):
        raise ValueError('Unexpected Moments hub script')
    struct.pack_into('>i', actions, 0x9b0, 0xa88-0x9b4)
    struct.pack_into('>B3xi', actions, 0xaac, 0x99, 0xab7-0xab4)
    actions[0xace] = 2
    raw = ui_patch.replace_entry(raw, '0', bytes(actions))[0]

    # Only replace BC3 blocks inside the second tile's dates and photo.
    # The classic uses its own texture (entry 2).
    from PIL import Image, ImageDraw, ImageFont
    texture = xpr2.Texture(ui_patch.entry_data(raw, '4'))
    if (texture.format, texture.width, texture.height) != (xpr2.FMT_DXT45, 512, 1024):
        raise ValueError('Unexpected Moments hub texture')
    pixels = bytearray(texture.linear())
    branding = Path(__file__).resolve().parents[2] / 'shared/assets/branding'

    def put_blocks(image, x, y, preserve=()):
        buf = io.BytesIO()
        image.save(buf, 'DDS', pixel_format='DXT5')
        data = buf.getvalue()[128:]
        stride = image.width // 4 * 16
        for row in range(image.height // 4):
            offset = ((y//4 + row) * (texture.width//4) + x//4) * 16
            blocks = bytearray(data[row*stride:(row+1)*stride])
            if row < len(preserve):
                left, right = preserve[row]
                a, b = (left-x)//4*16, (right-x)//4*16
                blocks[a:b] = pixels[offset+a:offset+b]
            pixels[offset:offset+stride] = blocks

    # The tip of the NHL shield overlaps the first five rows of the photo.
    shield = ((176, 252), (180, 248), (184, 244), (196, 232), (208, 220))
    with Image.open(branding / 'moments-2026-27.png') as photo:
        if photo.size != (356, 428):
            raise ValueError('Moments artwork must be 356 x 428')
        put_blocks(photo.convert('RGBA'), 36, 72, shield)

    font = ImageFont.truetype(str(branding / 'fonts/Archivo-ExtraBold.ttf'), 38)
    for x, label in ((48, '2026'), (260, '2027')):
        field = Image.new('RGBA', (120, 40))
        draw = ImageDraw.Draw(field)
        for y in range(40):
            level = 255 - max(0, y-15)*2
            draw.line((0, y, 119, y), fill=(level, level, min(255, level+3)))
        draw.text((60, 20), label, font=font, anchor='mm', fill='#263446')
        put_blocks(field, x, 32)
    return ui_patch.big_replace(raw, '4', art_x360.refpack_compress(texture.with_linear(pixels)))


def season_texts(game):
    from legacy_roster.art import loc
    from roster_default import build_in_place
    for path in sorted((game / '_compiled/fe/loc').glob('nhl_*.db')):
        rel = path.relative_to(game / '_compiled')
        current = game / '_mods' / rel
        raw = (current if current.exists() else path).read_bytes()
        text = loc.LocFile(raw)
        for entry in text.entries:
            if entry[1] == 'TXT_SCENARIO_GROUP_2013':
                # Retain the language's own date separators and word for season.
                new = entry[2].replace('2015', '2026').replace('2016', '2027')
                if new != entry[2]:
                    entry[2] = new
                    changed = build_in_place(text, raw)
                    if not changed or loc.LocFile(changed).get(entry[1]) != new:
                        raise ValueError(f'Cannot update season in {path.name}')
                    yield rel, changed
                break


def build(game):
    stock, mods = game / '_compiled', game / '_mods'
    roster = Roster(game)
    manifest = json.loads((stock / MANIFEST).read_bytes())
    used = {m['id'] for m in manifest['season0']}
    outputs = {}
    # Preserve the disc rosters, objectives and IDs. Enable shifts only for skaters.
    for row in manifest['season0']:
        path = f"scenario/scenario_{row['id']}.big"
        raw = (stock / path).read_bytes()
        files = unpack(raw)
        row['hutcoins'] = files['set']['rewards']['hutcoins'] = HUT_COINS
        if 0 <= row['lockedplayerindex'] < 18:
            files['gamerules']['rules']['beaprobehaviour'] = 0
        outputs[path] = pack(raw, files)
    manifest['season1'] = []
    for moment in MOMENTS:
        if moment.id in used:
            raise ValueError(f'Duplicate Moment {moment.id}')
        used.add(moment.id)
        row, archive = scenario(stock / 'scenario', roster, moment)
        manifest['season1'].append(row)
        outputs[f'scenario/scenario_{moment.id}.big'] = archive
    outputs[HUB] = hub((stock / HUB).read_bytes())
    outputs.update(season_texts(game))
    outputs[MANIFEST] = encode(manifest)
    for rel, data in outputs.items():
        target = mods / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        tmp = target.with_suffix(target.suffix+'.tmp')
        tmp.write_bytes(data)
        tmp.replace(target)
    print(f'Built {len(MOMENTS)} local NHL Moments for 2026-27 in {mods}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', required=True, type=Path)
    parser.add_argument('--puckpeak', required=True)
    args = parser.parse_args()
    sys.path.insert(0, args.puckpeak)
    build(args.game)
