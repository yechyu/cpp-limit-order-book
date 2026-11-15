#!/usr/bin/env python3
"""Real TCP checks for gateway sequencing, bounds and in-process recovery."""
import concurrent.futures
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import unittest

BINARY = str(Path(sys.argv[1]).resolve())

class Peer:
    def __init__(self, port):
        self.sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        self.file=self.sock.makefile('rb')
    def send(self,line): self.sock.sendall((line+'\n').encode())
    def read(self):
        line=self.file.readline()
        if not line: raise AssertionError('unexpected EOF')
        return line.decode().strip()
    def request(self,line):
        self.send(line); response=self.read().split()
        if response[0]!='R': raise AssertionError(response)
        return response
    def close(self): self.file.close();self.sock.close()

class GatewayTests(unittest.TestCase):
    def setUp(self):
        self.errors=tempfile.TemporaryFile()
        self.server=subprocess.Popen([BINARY,'0','--queue','1','--replay','2','--sessions','16','--orders','4'],stdout=subprocess.PIPE,stderr=self.errors,text=True)
        line=self.server.stdout.readline()
        self.assertTrue(line.startswith('LISTENING '),line)
        self.port=int(line.rsplit(':',1)[1]); self.peers=[]
    def tearDown(self):
        for p in self.peers:p.close()
        alive=self.server.poll() is None
        self.server.terminate();self.server.wait(timeout=5)
        self.server.stdout.close();self.errors.seek(0);diagnostics=self.errors.read().decode();self.errors.close()
        self.assertTrue(alive,diagnostics);self.assertEqual(diagnostics,'')
    def connect(self,name,ack=0):
        for _ in range(200):
            p=Peer(self.port);p.send(f'HELLO {name} {ack}');response=p.read()
            if response!='ERROR SESSION_IN_USE':
                self.peers.append(p);return p,response
            p.close();time.sleep(.005)
        self.fail('session did not become available')
    def test_price_time_matching_and_session_ownership(self):
        a,w=self.connect('a');self.assertTrue(w.startswith('WELCOME a 1'))
        b,_=self.connect('b')
        self.assertEqual(a.request('REQ 1 L 10 B 100 5')[3:8],['ACCEPTED','10','0','5','0'])
        self.assertEqual(b.request('REQ 1 M 20 S 3')[3:8],['ACCEPTED','20','3','0','1'])
        self.assertEqual(a.request('REQ 2 Q 10')[3:7],['OPEN','10','0','2'])
        self.assertEqual(b.request('REQ 2 C 10')[3],'NOT_FOUND')
        self.assertEqual(a.request('REQ 3 C 10')[3],'CANCELLED')
        self.assertEqual(a.request('REQ 4 Q 10')[3],'NOT_FOUND')
    def test_duplicate_conflict_and_gap_do_not_reapply(self):
        p,_=self.connect('seq');p.send('REQ 1 L 1 B 99 2');first=p.read()
        p.send('REQ 1 L 1 B 99 2');self.assertEqual(p.read(),first)
        p.send('REQ 1 L 1 B 99 3');self.assertEqual(p.read(),'ERROR SEQUENCE_CONFLICT')
        p.send('REQ 3 C 1');self.assertEqual(p.read(),'ERROR SEQUENCE_GAP 2')
        self.assertEqual(p.request('REQ 2 Q 1')[6],'2')
    def test_reconnect_replays_without_reexecution(self):
        p,_=self.connect('recover');p.send('REQ 1 L 1 B 99 2');first=p.read()
        p.send('REQ 2 C 1');second=p.read();p.close();self.peers.remove(p)
        q,welcome=self.connect('recover',0)
        self.assertTrue(welcome.startswith('WELCOME recover 3'))
        self.assertEqual(q.read(),first);self.assertEqual(q.read(),second)
        self.assertEqual(q.request('REQ 3 Q 1')[3],'NOT_FOUND')
    def test_replayed_cancel_cannot_remove_a_reused_order_identifier(self):
        p,_=self.connect('reuse')
        p.request('REQ 1 L 1 B 99 2');p.send('REQ 2 C 1');cancelled=p.read()
        p.request('REQ 3 L 1 B 99 7')
        p.send('REQ 2 C 1');self.assertEqual(p.read(),cancelled)
        self.assertEqual(p.request('REQ 4 Q 1')[6],'7')
    def test_recovery_window_expires_explicitly(self):
        p,_=self.connect('window')
        for seq in range(1,4):p.request(f'REQ {seq} Q 1')
        p.close();self.peers.remove(p)
        q,error=self.connect('window',0);self.assertEqual(error,'ERROR RECOVERY_WINDOW_EXPIRED 2')
        q.send('HELLO window 3');self.assertTrue(q.read().startswith('WELCOME window 4'))
        q.send('REQ 1 Q 1');self.assertEqual(q.read(),'ERROR REPLAY_EXPIRED')
    def test_fragmentation_and_half_close_with_bounded_queue(self):
        p,_=self.connect('frames')
        for fragment in [b'REQ 1 L 1 B ',b'99 1\nREQ 2 C 1\n',b'REQ 3 Q 1\n']:
            p.sock.sendall(fragment)
        p.sock.shutdown(socket.SHUT_WR)
        results=[p.read().split() for _ in range(3)]
        self.assertEqual([x[1] for x in results],['1','2','3'])
        self.assertEqual([x[3] for x in results],['ACCEPTED','CANCELLED','NOT_FOUND'])
        self.assertEqual(p.file.read(1),b'')
    def test_order_capacity_and_invalid_fields(self):
        p,_=self.connect('capacity')
        for seq in range(1,5):self.assertEqual(p.request(f'REQ {seq} L {seq} B 99 1')[3],'ACCEPTED')
        self.assertEqual(p.request('REQ 5 L 5 B 99 1')[3],'ORDER_CAPACITY')
        self.assertEqual(p.request('REQ 6 C 1')[3],'CANCELLED')
        self.assertEqual(p.request('REQ 7 L 5 B 99 1')[3],'ACCEPTED')
        self.assertEqual(p.request('REQ 8 L 7 B -1 1')[3],'INVALID')
        self.assertEqual(p.request('REQ 9 L 7 B 99 0')[3],'INVALID')
        self.assertEqual(p.request('REQ 10 C 5')[3],'CANCELLED')
        self.assertEqual(p.request('REQ 11 L 8 S 70000 1')[3],'PRICE_BAND')
        self.assertEqual(p.request('REQ 12 Q 8')[3],'NOT_FOUND')
    def test_session_capacity_and_active_connection(self):
        p,_=self.connect('active')
        other=Peer(self.port);self.peers.append(other);other.send('HELLO active 0')
        self.assertEqual(other.read(),'ERROR SESSION_IN_USE')
        for i in range(15):self.connect(f's{i}')
        q,error=self.connect('overflow');self.assertEqual(error,'ERROR SESSION_CAPACITY')
    def test_invalid_or_overlong_frames(self):
        p=Peer(self.port);self.peers.append(p)
        p.send('REQ 1 Q 1');self.assertEqual(p.read(),'ERROR HELLO_REQUIRED')
        p.sock.sendall(b'x'*257+b'\n');self.assertEqual(p.read(),'ERROR FRAME_LIMIT')
        self.assertEqual(p.file.read(1),b'')
        q,w=self.connect('healthy');self.assertTrue(w.startswith('WELCOME'))
    def test_concurrent_clients_preserve_responses(self):
        def work(client):
            p=Peer(self.port)
            try:
                p.send(f'HELLO worker{client} 0');self.assertTrue(p.read().startswith('WELCOME'))
                # Query traffic avoids the deliberately small global order cap.
                p.sock.sendall(''.join(f'REQ {i} Q 1\n' for i in range(1,201)).encode())
                values=[p.read().split() for _ in range(200)]
                self.assertEqual([int(v[1]) for v in values],list(range(1,201)))
                self.assertTrue(all(v[3]=='NOT_FOUND' for v in values))
            finally:p.close()
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:list(pool.map(work,range(4)))

if __name__=='__main__':unittest.main(argv=[sys.argv[0]],verbosity=2)
