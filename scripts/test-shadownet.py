#!/usr/bin/env python3
"""ShadowNet's client (shadownet/) against a private server that this script starts itself.

  scripts/test-shadownet.py CANE_SHADOWNET_TESTS WARRIORSPY

CANE_SHADOWNET_TESTS is the built bin/cane-shadownet-tests, WARRIORSPY the program of github.com/FridiNaTor1/WarriorSpy
(1.4.0 or newer). Every call is a process of its own, as the launcher and the games are. Nothing but 127.0.0.1 is
asked: the client is told of the private server by SHADOWNET_SERVER, which names no other machine.
"""
import concurrent.futures
import json
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

GAMES = ('sly1', 'sly2', 'sly3', 'hackpack', 'sly4')
ARCADES = ('SparkRunner', 'SystemCracker', 'AlterEgo')
BOARDS = [f'hackpack.{a}.{a}{chr(65 + i)}' for a in ARCADES for i in range(20)]
SLOTS = {'sly1': 'slot{}.sav', 'sly2': 'save{}', 'sly3': 'save{}', 'hackpack': 'SAVE_{:02}/save.dat', 'sly4': 'SAVE_{:02}/save.dat'}
checks = failed = 0


def check(ok, what, more=''):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f'FAILED {what} {more}', flush=True)


class Server:
    def __init__(self, program, folder):
        self.program, self.folder, self.child = program, folder, None
        folder.mkdir()
        held = [socket.create_server(('127.0.0.1', 0)) for _ in range(6)]
        self.ports = [s.getsockname()[1] for s in held]
        for s in held:
            s.close()
        master, natneg, self.port, chat, listing, web = self.ports
        titles = ''.join(f'[title:{g}]\naccounts=shared\nservices=accounts, cloud, news\ncloud_ops=1000\nboard_results=1000\n' for g in GAMES)
        (folder / 'server.ini').write_text(
            f'[server]\nbind=127.0.0.1\nallow=any\ndatabase=a.sqlite3\nkey=a.key\nlog=server.log\npassword_cost=4\n'
            f'[ports]\nmaster={master}\nnatneg={natneg}\naccount={self.port}\nchat={chat}\nlist={listing}\n'
            f'[web]\nbind=127.0.0.1\nport={web}\nsecure=0\n[games]\nshared=TESTKEY\n{titles}'
            f'[limits]\nclients_per_ip=10000\nhandshakes_per_ip=1000000\nlogin_failures=10000\nboard_reads=1000\nactivity_ops=1000\n')
        self.start()
        out = subprocess.run([program, 'public-key', 'server.ini'], cwd=folder, capture_output=True, text=True, check=True).stdout
        key = next(word for word in out.split() if len(word) == 64)
        self.pin = key

    def start(self):
        self.child = subprocess.Popen([self.program, 'run', 'server.ini'], cwd=self.folder, stdout=subprocess.PIPE,
                                      stderr=(self.folder / 'output.log').open('a'), text=True)
        assert self.child.stdout.readline().strip() == 'WarriorSpy ready', 'the server did not start'

    def stop(self):
        self.child.send_signal(signal.SIGTERM)
        self.child.wait(15)


class Cut:
    """A way to the server that breaks after so many bytes from the client and from the server."""

    def __init__(self, port, up, down):
        self.port, self.limits = port, (up, down)
        self.listener = socket.create_server(('127.0.0.1', 0))
        self.here = self.listener.getsockname()[1]
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while True:
            try:
                client, _ = self.listener.accept()
            except OSError:
                return
            server = socket.create_connection(('127.0.0.1', self.port))

            def pump(a, b, limit):
                try:
                    while limit != 0:
                        data = a.recv(65536 if limit < 0 else min(limit, 65536))
                        if not data:
                            break
                        b.sendall(data)
                        limit = limit if limit < 0 else limit - len(data)
                except OSError:
                    pass
                for s in (a, b):
                    try:
                        s.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass

            def both(client, server):
                back = threading.Thread(target=pump, args=(server, client, self.limits[1]), daemon=True)
                back.start()
                pump(client, server, self.limits[0])
                back.join()
                client.close()
                server.close()

            threading.Thread(target=both, args=(client, server), daemon=True).start()
            del client, server


class Delayed:
    """A way to the server whose answers come so many seconds late, or never (None)."""

    def __init__(self, port, delay):
        self.port, self.delay = port, delay
        self.listener = socket.create_server(('127.0.0.1', 0))
        self.here = self.listener.getsockname()[1]
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        def pump(a, b, delay):
            try:
                while data := a.recv(65536):
                    time.sleep(delay or 0)
                    if delay is not None:
                        b.sendall(data)
                b.shutdown(socket.SHUT_WR)
            except OSError:
                pass

        while True:
            client, _ = self.listener.accept()
            server = socket.create_connection(('127.0.0.1', self.port))
            threading.Thread(target=pump, args=(client, server, 0), daemon=True).start()
            threading.Thread(target=pump, args=(server, client, self.delay), daemon=True).start()


class Device:
    """A computer with a session folder of its own."""

    def __init__(self, tests, folder, server):
        self.tests, self.folder, self.server = tests, folder, server
        folder.mkdir()

    def __call__(self, *arguments, port=None, component='launcher', pin=None):
        env = {**os.environ, 'SAFEHOUSE_SHADOWNET_DIR': str(self.folder / 'shadownet'), 'COMPONENT': component,
               'SHADOWNET_SERVER': f'127.0.0.1:{port or self.server.port}:{pin or self.server.pin}'}
        done = subprocess.run([self.tests, '--cli', *map(str, arguments)], env=env, capture_output=True, text=True, timeout=60)
        assert done.returncode == 0, (arguments, done.stdout, done.stderr)
        return json.loads(done.stdout)

    def session(self):
        path = self.folder / 'shadownet/session.json'
        return json.loads(path.read_text()) if path.exists() else None


def ok(answer, what):
    check(answer['ok'], what, answer)
    return answer.get('value') or {}


def refused(answer, code, what):
    check(not answer['ok'] and answer['code'] == code, f'{what}: {code}', answer)
    return answer.get('data') or {}


def accounts(one, two, server):
    refused(one('register', 'S.y', 'correct horse'), 'invalid_thieftag', 'a name that is none')
    refused(one('register', 'Raccoon', 'short'), 'weak_password', 'a short password')
    check(ok(one('register', 'Raccoon', 'Correct horse 9!'), 'a new account')['account']['thieftag'] == 'Raccoon', 'its name')
    saved = one.session()
    check(sorted(saved) == ['account', 'device_key'] and 'horse' not in json.dumps(saved), 'the session has no password', sorted(saved))
    check(ok(one('account'), 'signed in in the next process')['account'] == saved['account'], 'the same account')
    refused(two('register', 'RACCOON', 'Other password'), 'thieftag_taken', 'the name in capitals')
    refused(two('register', 'Racc0on', 'Other password'), 'thieftag_taken', 'a name that looks the same')
    ok(two('register', 'Raccoon', 'Correct horse 9!'), 'the own account again, as after a lost answer')
    refused(two('login', 'Raccoon', 'wrong'), 'invalid_credentials', 'a wrong password')
    refused(two('login', 'Nobody', 'Correct horse 9!'), 'invalid_credentials', 'an unknown name')
    ok(two('logout'), 'signed out')
    check(two.session() is None, 'no session is left')
    refused(two('account'), 'signed_out', 'after signing out')
    ok(one('account'), 'the other device stays signed in')
    ok(two('login', 'raccoon', 'Correct horse 9!'), 'signed in with small letters')
    # The password: every device signs in anew, this one at once
    refused(one('password', 'wrong', 'Better horse'), 'wrong_password', 'change with a wrong password')
    ok(one('password', 'Correct horse 9!', 'Better horse'), 'a new password')
    ok(one('account'), 'this device is signed in')
    refused(two('account'), 'signed_out', 'the other device')
    check(two.session() is None, 'and has no session')
    ok(two('login', 'Raccoon', 'Better horse'), 'signed in with the new one')
    ok(two('everywhere', 'Better horse'), 'out everywhere')
    refused(one('account'), 'signed_out', 'the first device')
    for device in (one, two):
        ok(device('login', 'Raccoon', 'Better horse'), 'in again')
    # Nobody else's server
    refused(one('account', pin='0' * 64), 'network', 'a server with another key')
    ok(one('account'), 'the session stays')


def saves(one, two, work):
    check(ok(one('saves'), 'no saves yet')['saves'] == [], 'none')
    refused(one('meta', 'sly2'), 'no_save', 'no save')
    refused(one('download', 'sly2', work / 'x'), 'no_save', 'nothing to download')
    refused(one('delete-save', 'sly2'), 'no_save', 'nothing to delete')
    for n, game in enumerate(GAMES):
        size = (1, 60000, 60001, 200000, 4 << 20)[n]
        first, second = os.urandom(size), os.urandom(size)
        (work / 'first').write_bytes(first)
        (work / 'second').write_bytes(second)
        meta = ok(one('upload', game, work / 'first', f'{game}: Épisode 1 – 5 %', 0), f'{game}: the first upload')['save']
        check(meta['summary'] == f'{game}: Épisode 1 – 5 %' and meta['progress'] == {'percent': 5} and meta['size'] == size, 'its description', meta)
        seen = ok(two('meta', game, component=game), f'{game}: seen on the other device')['save']
        check(seen == meta, 'the same', (seen, meta))
        ok(two('download', game, work / 'down', component=game), f'{game}: down')
        check((work / 'down').read_bytes() == first, f'{game}: the same bytes')
        # Two devices: the one that has not seen the newest save cannot replace it
        newer = ok(two('upload', game, work / 'second', 'newer', seen['revision'], component=game), f'{game}: replaced')['save']
        now = refused(one('upload', game, work / 'first', 'older', meta['revision']), 'save_conflict', f'{game}: a blind upload')
        check(now['current'] == newer, 'what is there now', now)
        now = refused(one('upload', game, work / 'first', 'older', 0), 'save_conflict', f'{game}: an upload that saw nothing')
        check(now['current'] == newer, 'what is there now', now)
        ok(one('download', game, work / 'down'), f'{game}: down again')
        check((work / 'down').read_bytes() == second, f'{game}: the newer bytes')
        ok(one('upload', game, work / 'first', 'mine', newer['revision']), f'{game}: chosen by the player')
        ok(one('upload', game, work / 'second', 'any', -1), f'{game}: whatever is there')
    listed = ok(one('saves'), 'all saves')['saves']
    check(sorted(s['game'] for s in listed) == sorted(GAMES) and all(s['summary'] == 'any' for s in listed), 'five of them', listed)
    (work / 'big').write_bytes(bytes((4 << 20) + 1))
    refused(one('upload', 'sly1', work / 'big', '', -1), 'save_too_large', 'too large')
    # A game's own menu: up from slot 1, down into slot 2
    for game in GAMES:
        slots = work / f'user-{game}'
        first = 0 if 'SAVE' in SLOTS[game] else 1
        source, target = (slots / 'Saves' / SLOTS[game].format(first + n) for n in (0, 1))
        source.parent.mkdir(parents=True)
        source.write_bytes(b'slot one of ' + game.encode())
        said = ok(one('crosssave', game, slots, component=game), f'{game}: its Load menu')
        check([s['outcome'] for s in said] == [0, 0, 0, 0] and said[2]['summary'] == 'Slot one', 'every step', said)
        check(target.is_file() and target.read_bytes() == source.read_bytes(), f'{game}: slot 2', list(slots.rglob('*')))
    ok(one('delete-save', 'sly3'), 'deleted')
    refused(two('meta', 'sly3'), 'no_save', 'gone')


def boards(one, two, three, server):
    for n, board in enumerate(BOARDS):
        best = ok(one('submit', board, 1000 + n, component='hackpack'), f'{board}: handed in')
        check(best['personal_best'] and best['best'] == {'value': 1000 + n, 'rank': 1}, 'the first', best)
        ok(three('submit', board, 5000, component='hackpack'), f'{board}: another player')
        less = ok(one('submit', board, 7, component='hackpack'), f'{board}: a worse one')
        check(not less['personal_best'] and less['best'] == {'value': 1000 + n, 'rank': 2}, 'the best stays', less)
        lines = ok(one('board', board), f'{board}: read')
        check([(e['rank'], e['thieftag'], e['value']) for e in lines['entries']] == [(1, 'Badger', 5000), (2, 'Raccoon', 1000 + n)], 'its lines', lines)
        check(lines['entries'][0]['platform'] and lines['entries'][0]['created_at'] > 1700000000, 'platform and time', lines)
    board = BOARDS[0]
    check(ok(one('me', board), 'the own line')['best']['rank'] == 2, 'the second')
    check([e['rank'] for e in ok(one('board', board, 'around'), 'around')['entries']] == [1, 2], 'both')
    check([e['thieftag'] for e in ok(one('board', board, 'friends'), 'friends')['entries']] == ['Raccoon'], 'no friends: only oneself')
    check(ok(one('board', board, 'global', 1), 'from the second')['entries'][0]['rank'] == 2, 'the second')
    ok(two('logout'), 'out')
    check(len(ok(two('board', board), 'read without an account')['entries']) == 2, 'the lines')
    refused(two('board', board, 'around'), 'signed_out', 'around whom?')
    refused(one('board', 'hackpack.AlterEgo.AlterEgoU'), 'unknown_board', 'no such stage')
    refused(one('submit', 'sly2.any', 5), 'unknown_board', 'no boards for runs')
    refused(one('submit', board, 100000000), 'implausible', 'a score that no stage gives')
    check(not (one.folder / 'shadownet/scores.json').read_text().strip('{}'), 'and it does not wait')
    ok(two('login', 'Raccoon', 'Better horse'), 'in')


def together(one, two, work):
    """The launcher and the game with one session, at the same time."""
    data = work / 'together'
    data.write_bytes(os.urandom(300000))
    calls = [(c, *call) for call in (('account',), ('saves',), ('board', BOARDS[5], 'around'), ('upload', 'sly2', data, 'together', -1))
             for c in ('launcher', 'hackpack')]
    calls += [('hackpack' if n % 2 else 'launcher', 'submit', BOARDS[40 + n], 700000 + n) for n in range(8)]
    with concurrent.futures.ThreadPoolExecutor(len(calls)) as pool:
        for call, answer in zip(calls, pool.map(lambda c: one(*c[1:], component=c[0]), calls)):
            ok(answer, f'at the same time: {call}')
    check((one.folder / 'shadownet/scores.json').read_text() == '{}', 'no score is left behind')
    check(all(ok(one('me', BOARDS[40 + n]), 'its best')['best']['value'] == 700000 + n for n in range(8)), 'every score is there')
    # A password changed in the launcher while the game goes on: the game takes the new session
    ok(one('password', 'Better horse', 'Better horse'), 'a new session')
    ok(one('saves', component='sly2'), 'the game has it, too')
    ok(two('login', 'Raccoon', 'Better horse'), 'the other device signs in again')


def trophies(one, two, work):
    a, b = work / 'a.json', work / 'b.json'
    for number in range(50):
        if number % 2:
            one('trophy-unlock', a, 'sly4', number, 1700000000 + number)
        else:
            two('trophy-unlock', b, 'sly4', number, 1700000000 + number)
    one('trophy-unlock', a, 'sly4', 0, 1600000000)
    ok(one('trophy-sync', a, 'sly4', component='sly4'), 'Sly 4: one device')
    all_of_them = ok(two('trophy-sync', b, 'sly4', component='sly4'), 'Sly 4: the other')
    check(len(all_of_them['unlocked']) == 50 and all_of_them['unlocked'][0] == {'id': 0, 'at': 1600000000} and not all_of_them['dirty'], 'all 50', all_of_them)
    check(len(ok(one('trophy-sync', a, 'sly4'), 'again')['unlocked']) == 50, 'on both')
    c = work / 'c.json'
    check(ok(one('trophy-sync', c, 'hackpack'), 'none yet')['unlocked'] == [], 'none')
    one('trophy-unlock', c, 'hackpack', 14, 1700000000)
    check(ok(one('trophy-sync', c, 'hackpack'), 'Hackpack')['unlocked'] == [{'id': 14, 'at': 1700000000}], 'the last one')
    # Sly 1, 2 and 3: 36 each, on two devices, in the launcher and from the game itself
    for game in ('sly1', 'sly2', 'sly3'):
        a, b = work / f'{game}-a.json', work / f'{game}-b.json'
        for number in range(36):
            (one if number < 20 else two)('trophy-unlock', a if number < 20 else b, game, number, 1700000000 + number)
        two('trophy-unlock', b, game, 5, 1600000005)
        ok(one('trophy-sync', a, game, component=game), f'{game}: one device')
        both = ok(two('trophy-sync', b, game, component=game), f'{game}: the other')
        check([t['id'] for t in both['unlocked']] == list(range(36)) and both['unlocked'][5]['at'] == 1600000005 and not both['dirty'], f'{game}: all 36', both)
        check(ok(one('trophy-sync', a, game), 'again')['unlocked'] == both['unlocked'], f'{game}: on both')


def gone(one, server, work):
    """The connection breaks at every point of every request; then there is no server at all."""
    board, data = BOARDS[1], work / 'data'
    data.write_bytes(os.urandom(150000))
    ok(one('upload', 'sly1', data, 'kept', -1), 'a save')
    kept = data.read_bytes()
    (work / 'other').write_bytes(os.urandom(150000))
    fresh = work / 'gone.json'
    one('trophy-unlock', fresh, 'hackpack', 3, 1700000000)
    calls = {
        'account': ('account',), 'saves': ('saves',), 'upload': ('upload', 'sly1', work / 'other', 'x', -1), 'download': ('download', 'sly1', work / 'd'),
        'submit': ('submit', board, 999999), 'board': ('board', board), 'around': ('board', board, 'around'),
        'trophies': ('trophy-sync', fresh, 'hackpack'), 'login': ('login', 'Raccoon', 'Better horse'), 'password': ('password', 'wrong', 'Better horse')}
    # (up, down): bytes that get through. 36 and 80 are the greeting.
    cuts = [(0, -1), (20, -1), (36, -1), (60, -1), (-1, 0), (-1, 40), (-1, 80), (-1, 81), (-1, 95)]
    for name, call in calls.items():
        for up, down in cuts + ([(70000, -1), (140000, -1)] if name == 'upload' else [(-1, 300), (-1, 100000)] if name == 'download' else []):
            time.sleep(0.4 if name in ('upload', 'download') else 0)   # (the server lets go of the transfer that broke before)
            refused(one(*call, port=Cut(server.port, up, down).here), 'network', f'{name} cut at {up}, {down}')
    check(one.session() is not None, 'still signed in')
    ok(one('download', 'sly1', work / 'd'), 'the save')
    check((work / 'd').read_bytes() == kept, 'a broken upload changed nothing')
    check(json.loads(fresh.read_text())['dirty'], 'the trophy waits')
    server.stop()
    start = time.time()
    for name, call in calls.items():
        refused(one(*call), 'network', f'{name} without a server')
    check(time.time() - start < 5, 'nobody waits for a server that is not there')
    refused(one('submit', board, 1000500), 'network', 'a better score without a server')
    refused(one('submit', BOARDS[2], 77777), 'network', 'and on another board')
    waiting = json.loads((one.folder / 'shadownet/scores.json').read_text())
    check(list(waiting.values()) == [{'SparkRunnerB': 1000500, 'SparkRunnerC': 77777}], 'the best ones wait', waiting)
    ok(one('logout'), 'signing out works without a server')
    server.start()
    ok(one('login', 'Raccoon', 'Better horse'), 'the server is back')
    ok(one('waiting'), 'the scores are handed in')
    check(ok(one('me', board), 'the first')['best']['value'] == 1000500 and ok(one('me', BOARDS[2]), 'the second')['best']['value'] == 77777, 'both')
    check((one.folder / 'shadownet/scores.json').read_text() == '{}', 'none waits')
    check(not ok(one('trophy-sync', fresh, 'hackpack'), 'the trophy')['dirty'], 'does not wait either')


def quitting(one, server, work):
    """The player quits while a request is under way: a save goes up if that takes a moment only, the rest waits."""
    user = work / 'quitting'
    slot = user / 'Saves/save1'
    slot.parent.mkdir(parents=True)
    slot.write_bytes(os.urandom(200000))
    whole = slot.read_bytes()
    for n, (name, delay) in enumerate((('a fast server', 0), ('a slow server', 0.5), ('a silent server', None))):
        way = Delayed(server.port, delay)

        def ending(*arguments):
            start = time.time()
            env = {**os.environ, 'SAFEHOUSE_SHADOWNET_DIR': str(one.folder / 'shadownet'), 'COMPONENT': 'sly2',
                   'SHADOWNET_SERVER': f'127.0.0.1:{way.here}:{server.pin}'}
            done = subprocess.run([one.tests, '--cli', 'ending', *map(str, arguments)], env=env, capture_output=True, text=True, timeout=60)
            check(done.returncode == 0, f'{name}: {arguments[0]}: the end', (done.returncode, done.stderr))
            return time.time() - start

        one('delete-save', 'sly2')
        took = ending('upload', 'sly2', user, 0)
        check(took < (7 if delay is not None else 10), f'{name}: the end with an upload', took)
        check(one('meta', 'sly2')['ok'] == (delay is not None), f'{name}: the save is there')
        check(slot.read_bytes() == whole and [p.name for p in slot.parent.iterdir()] == ['save1'], f'{name}: the local save')
        took = ending('meta', 'sly2', user)
        check(took < 1.5, f'{name}: the end with a question', took)
        board, best = BOARDS[40 + n], 2000000 + n
        took = ending('score', board, best)
        check(took < 1.5, f'{name}: the end with a score', took)
        kept = json.loads((one.folder / 'shadownet/scores.json').read_text())
        check((kept == {}) == (delay == 0), f'{name}: the score waits unless it is there', kept)
        ok(one('waiting'), f'{name}: the next start')
        check(ok(one('me', board), f'{name}: the score')['best']['value'] == best, f'{name}: it arrived')
        trophy = work / f'quitting-{n}.json'
        ok(one('trophy-unlock', trophy, 'hackpack', 3), f'{name}: a trophy')
        took = ending('trophy', trophy, 'hackpack')
        check(took < 1.5, f'{name}: the end with a trophy', took)
        check(3 in [t['id'] for t in json.loads(trophy.read_text())['unlocked']], f'{name}: it is kept')
        check(not ok(one('trophy-sync', trophy, 'hackpack'), f'{name}: the next start')['dirty'], f'{name}: the trophy arrived')


def end(one, two):
    refused(one('delete', 'wrong'), 'wrong_password', 'delete with a wrong password')
    ok(one('delete', 'Better horse'), 'the account is deleted')
    check(one.session() is None, 'no session')
    refused(two('saves'), 'signed_out', 'the other device')
    refused(two('login', 'Raccoon', 'Better horse'), 'invalid_credentials', 'there is no such account')
    check([e['thieftag'] for e in ok(two('board', BOARDS[0]), 'the board')['entries']] == ['Badger'], 'without the player')


def main():
    tests, program = (str(Path(a).resolve()) for a in sys.argv[1:3])
    with tempfile.TemporaryDirectory(prefix='shadownet-') as name:
        work = Path(name)
        server = Server(program, work / 'server')
        try:
            one, two, three = (Device(tests, work / n, server) for n in ('one', 'two', 'three'))
            ok(three('register', 'Badger', 'Honey badger'), 'the other player')
            parts = {'accounts': lambda: accounts(one, two, server), 'saves': lambda: saves(one, two, work),
                     'boards': lambda: boards(one, two, three, server), 'together': lambda: together(one, two, work),
                     'trophies': lambda: trophies(one, two, work),
                     'the server goes': lambda: gone(one, server, work), 'quitting': lambda: quitting(one, server, work),
                     'the end': lambda: end(one, two)}
            for part, run in parts.items():
                before, bad, start = checks, failed, time.time()
                run()
                print(f'{part}: {checks - before} checks, {failed - bad} failed ({time.time() - start:.1f} s)', flush=True)
        finally:
            server.stop()
    print(f'{checks} checks, {failed} failed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
