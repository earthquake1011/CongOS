#!/usr/bin/env python3
"""Stand-in for the Claude API: answers with a fixed script of tool calls, to test Claude Code on CongOS without an account. Prints what each tool returned."""
import json, sys, http.server
STEPS = [('Bash', {'command': 'uname -a; pwd; for i in 1 2 3; do echo line $i; done | tac 2>/dev/null || echo no tac; ls /bin | wc -l', 'description': 'Look around'}),
    ('Write', {'file_path': '/D/demo/hello.sh', 'content': '#!/bin/sh\necho "Hello from CongOS"\nexit 3\n'}), ('Read', {'file_path': '/D/demo/hello.sh'}), ('Edit', {'file_path': '/D/demo/hello.sh', 'old_string': 'exit 3', 'new_string': 'exit 0'}),
    ('Bash', {'command': 'chmod +x hello.sh && ./hello.sh && cat hello.sh', 'description': 'Run it'}), ('Bash', {'command': 'grep -rn Hello /D/demo; sleep 1; echo done; false', 'description': 'Search, wait, fail'}), ('Bash', {'command': 'sleep 30 & echo started $!', 'description': 'Background job'})]
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def out(self, body, ct='application/json'): self.send_response(200); self.send_header('content-type', ct); self.send_header('content-length', str(len(body))); self.end_headers(); self.wfile.write(body)
    def do_GET(self): self.out(b'{}')
    do_HEAD = do_GET
    def do_POST(self):
        q = json.loads(self.rfile.read(int(self.headers.get('content-length') or 0)) or b'{}'); ms = q.get('messages') or []
        if 'messages' not in self.path or 'count_tokens' in self.path: return self.out(b'{"input_tokens": 10}')
        names = {t.get('name') for t in q.get('tools') or []}; n = sum(1 for m in ms if m['role'] == 'user' and isinstance(m['content'], list) for b in m['content'] if b.get('type') == 'tool_result')
        if n and names:
            b = [b for m in ms if m['role'] == 'user' and isinstance(m['content'], list) for b in m['content'] if b.get('type') == 'tool_result']; c = b[-1].get('content'); c = c if isinstance(c, str) else ' '.join(x.get('text', '') for x in c or []); print(f'[{n}] {STEPS[n - 1][0]}{" (error)" if b[-1].get("is_error") else ""}: {c[:400]!r}', flush=True)
        step = STEPS[n] if names and n < len(STEPS) else None; blk = {'type': 'tool_use', 'id': f'toolu_{n:020}', 'name': step[0], 'input': {}} if step else {'type': 'text', 'text': ''}; delta = {'type': 'input_json_delta', 'partial_json': json.dumps(step[1])} if step else {'type': 'text_delta', 'text': 'All tools work on CongOS.'}; u = {'input_tokens': 10, 'output_tokens': 10}
        ev = [('message_start', {'message': {'id': 'msg_1', 'type': 'message', 'role': 'assistant', 'model': q.get('model'), 'content': [], 'stop_reason': None, 'stop_sequence': None, 'usage': u}}), ('content_block_start', {'index': 0, 'content_block': blk}), ('content_block_delta', {'index': 0, 'delta': delta}), ('content_block_stop', {'index': 0}), ('message_delta', {'delta': {'stop_reason': 'tool_use' if step else 'end_turn', 'stop_sequence': None}, 'usage': u}), ('message_stop', {})]
        if q.get('stream'): self.out(''.join(f'event: {k}\ndata: {json.dumps({"type": k, **v})}\n\n' for k, v in ev).encode(), 'text/event-stream')
        else: self.out(json.dumps({**ev[0][1]['message'], 'content': [{**blk, **({'input': step[1]} if step else {'text': delta['text']})}], 'stop_reason': 'tool_use' if step else 'end_turn'}).encode())
http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
