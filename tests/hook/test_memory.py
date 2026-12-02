#!/usr/bin/env python3
"""Host test of the zoom memory and of "the map comes back when there is nothing else to show" in libcpmap.so.
Zoom: one saved level (steps from the iPhone's default), changed ONLY by the zoom buttons; applied when the map first shows
and again every time the iPhone redraws its cluster UI (route start / end = suggestUI, our showUI), so a new or cancelled
route never changes it. Saved across sessions (a head-unit restart = a new session reading the file).
Withdrawal (suggestUI with no URLs): arrows take over; with no arrow shown for withdraw_hold_ms (no route) the map comes back;
while an arrow is shown (route) the arrows stay, and the map comes back once the arrow is gone."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from test_rx111 import make_stream
from test_turns import session, MAP, TURNS, CARD

CONF = 'zoom_in=2\nzoom_delay_ms=100\nwithdraw_hold_ms=800\n'


def zooms(part):
    r = []
    for l in part.splitlines():
        if 'sent changeMapZoomLevel ' in l:
            r.append(l.split('sent changeMapZoomLevel ', 1)[1].split()[0])
    return r


def net(part):
    z = zooms(part)
    return z.count('in') - z.count('out')


def shown(part):
    return [l.split('sent showUI ', 1)[1].rsplit(' to the iPhone', 1)[0] for l in part.splitlines() if 'sent showUI ' in l]


def main():
    avcc, units = make_stream(2)
    ok_all = True

    steps = [
        ('1 map shows (no saved level: zoom_in=2)', 'wait', 1.5),
        ('2 button in', 'zoom in', 0.6),
        ('3 button out, out', 'zoom out', 0.3),
        ('3b', 'zoom out', 0.8),
        ('4 route starts: iPhone redraws (suggestUI)', 'S %s %s' % (MAP, TURNS), 1.5),
        ('5 route changes: iPhone redraws again (card offered)', 'S %s %s %s' % (MAP, CARD, TURNS), 1.5),
        ('6 route ends: iPhone withdraws, no arrow', 'S', 0.4),
        ('6b map comes back', 'wait', 4.0),
        ('7 new route: arrow shown, then iPhone withdraws', 'arrow on', 0.2),
        ('7b withdraw', 'S', 2.0),
        ('8 route over: arrow gone', 'arrow off', 4.0),
        ('9 iPhone offers its UI again', 'S %s %s' % (MAP, TURNS), 1.5),
    ]
    rc, out, log, p, level = session('mem', steps, avcc, units, extra_conf=CONF)
    P = lambda i: p[steps[i][0]]
    checks = {
        'driver ran': rc == 0,
        '1 no saved level: zoom_in = 2 steps in (at the start)': zooms(log)[:2] == ['in', 'in'] and zooms(P(0)) == [],
        '2 button in: one step, level 3': zooms(P(1)) == ['in'] and 'zoom button in: level 3 (saved)' in P(1),
        '3 button out twice: level 1': zooms(P(2) + P(3)) == ['out', 'out'] and 'zoom button out: level 1 (saved)' in P(3),
        '4 route start redraw: level 1 again (1 step in)': zooms(P(4)) == ['in'] and 'zoom level 1 again' in P(4),
        '5 another redraw: level 1 again': zooms(P(5)) == ['in'],
        '6 withdrawn, no arrow: arrows released at once': 'withdrew the cluster map (arrows take over)' in P(6) and shown(P(6)) == [],
        '6b nothing else to show: the map comes back, map page asked, level 1 again': 'the map comes back' in P(7)
            and shown(P(7)) == [MAP] and zooms(P(7)) == ['in'],
        '7 withdrawn during a route (arrow shown): arrows stay': 'the map comes back' not in P(9) and shown(P(9)) == [],
        '8 arrow gone: the map comes back, level 1 again': 'the map comes back' in P(10) and shown(P(10)) == [MAP]
            and zooms(P(10)) == ['in'],
        '9 iPhone offers again: level 1 again (never the buttons\' level changed by routes)': zooms(P(11)) == ['in'],
        'saved level is 1': level == '1',
        'no stream errors': 'auth_failures 0' in log and 'FATAL' not in log,
    }
    print('== zoom memory and map back')
    for k, v in checks.items():
        print('  %s  %s' % ('ok  ' if v else 'FAIL', k))
        ok_all &= v
    if not all(checks.values()):
        for s in steps:
            print('---', s[0], zooms(p.get(s[0], '')), shown(p.get(s[0], '')))
        print(log)

    # head-unit restart: a new session reads the saved level (1), not zoom_in (2)
    rc, out, log, p, level = session('mem', [('1 map shows', 'wait', 1.5)], avcc, units, extra_conf=CONF, keep_level=True)
    again = rc == 0 and zooms(log) == ['in'] and 'zoom level 1 (' in log and level == '1'
    print('== after a restart\n  %s  the saved level 1 is applied (not zoom_in = 2)' % ('ok  ' if again else 'FAIL'))
    if not again:
        print(log)
    ok_all &= again

    # negative level: zoom out steps
    rc, out, log, p, level = session('neg', [('1', 'zoom out', 0.4), ('2', 'zoom out', 0.4), ('3', 'zoom out', 0.6),
                                            ('4 redraw', 'S %s' % MAP, 1.5)], avcc, units, extra_conf='zoom_in=0\nzoom_delay_ms=100\n')
    neg = rc == 0 and level == '-3' and zooms(p['4 redraw']) == ['out', 'out', 'out']
    print('== zoomed out below the default\n  %s  level -3 saved and re-applied as 3 steps out' % ('ok  ' if neg else 'FAIL'))
    if not neg:
        print(log)
    ok_all &= neg
    print('TEST', 'PASS' if ok_all else 'FAIL')
    sys.exit(0 if ok_all else 1)


if __name__ == '__main__':
    main()
