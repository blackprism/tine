#!/usr/bin/env python3
"""A tiny language server for the tests of tine (LspTest.fake).

It knows one text, "let alpha = 1;\nfoo(alpha, 2);\n", and answers:
- inlayHint: ": int" after alpha (a type), "x:" before the 2... of foo (a parameter, as parts);
- documentHighlight: the two alphas when the position is on one of them, else nothing;
- $/progress: "indexing" begun and reported (3/10, 30%) once initialized, ended at the first change;
- completion: "alphabet"; a diagnostic "first" on the opened text;
- documentSymbol: an error (the breadcrumb then takes the symbols of tree-sitter).

"$/crash" (a notification) ends the server with status 3: a server that crashes while ready.

"fake-lsp.py second" is a second server of the same language (LspTest.fakeServers): it completes
"beta", gives a hint "SECOND" and a diagnostic "second", and has nothing else.
"""
import json
import sys


def read():
    length = 0
    while True:
        line = sys.stdin.buffer.readline()
        if not line:
            return None
        line = line.strip()
        if not line:
            break
        if line.lower().startswith(b"content-length:"):
            length = int(line.split(b":")[1])
    return json.loads(sys.stdin.buffer.read(length))


def send(message):
    message["jsonrpc"] = "2.0"
    body = json.dumps(message).encode()
    sys.stdout.buffer.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    sys.stdout.buffer.flush()


def pos(line, character):
    return {"line": line, "character": character}


ALPHAS = [(0, 4), (1, 4)]
SECOND = len(sys.argv) > 1 and sys.argv[1] == "second"
ended = SECOND

while True:
    m = read()
    if m is None:
        break
    method = m.get("method")
    if method == "initialize" and SECOND:
        send({"id": m["id"], "result": {"capabilities": {
            "textDocumentSync": 2, "completionProvider": {}, "inlayHintProvider": True}}})
    elif method == "initialized" and SECOND:
        pass
    elif method == "textDocument/didOpen":
        uri = m["params"]["textDocument"]["uri"]
        send({"method": "textDocument/publishDiagnostics", "params": {"uri": uri, "diagnostics": [
            {"range": {"start": pos(0, 0), "end": pos(0, 3)}, "severity": 2, "message": "second" if SECOND else "first"}]}})
    elif method == "textDocument/completion":
        send({"id": m["id"], "result": [{"label": "beta" if SECOND else "alphabet"}]})
    elif method == "textDocument/inlayHint" and SECOND:
        send({"id": m["id"], "result": [{"position": pos(0, 0), "label": "SECOND"}]})
    elif method == "initialize":
        send({"id": m["id"], "result": {"capabilities": {
            "completionProvider": {},
            "textDocumentSync": 2,
            "inlayHintProvider": True,
            "documentHighlightProvider": {},
            "documentSymbolProvider": True,
        }}})
    elif method == "initialized":
        send({"id": "p1", "method": "window/workDoneProgress/create", "params": {"token": "idx"}})
        send({"method": "$/progress", "params": {"token": "idx", "value": {"kind": "begin", "title": "indexing", "percentage": 0}}})
        send({"method": "$/progress", "params": {"token": "idx", "value": {"kind": "report", "message": "3/10", "percentage": 30}}})
    elif method == "textDocument/didChange" and not ended:
        ended = True
        send({"method": "$/progress", "params": {"token": "idx", "value": {"kind": "end"}}})
    elif method == "textDocument/inlayHint":
        send({"id": m["id"], "result": [
            {"position": pos(0, 9), "label": ": int", "kind": 1},
            {"position": pos(1, 11), "label": [{"value": "x"}, {"value": ":"}], "kind": 2, "paddingRight": True},
        ]})
    elif method == "textDocument/documentHighlight":
        p = m["params"]["position"]
        on = any(p["line"] == l and c <= p["character"] <= c + 5 for (l, c) in ALPHAS)
        result = [{"range": {"start": pos(l, c), "end": pos(l, c + 5)}, "kind": 1} for (l, c) in ALPHAS] if on else []
        send({"id": m["id"], "result": result})
    elif method == "textDocument/documentSymbol":
        send({"id": m["id"], "error": {"code": -32603, "message": "symbols are broken"}})
    elif method == "$/crash":
        sys.exit(3)
    elif method == "shutdown":
        send({"id": m["id"], "result": None})
    elif method == "exit":
        break
    elif "id" in m and method is not None:
        send({"id": m["id"], "result": None})
