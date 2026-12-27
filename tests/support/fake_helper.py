#!/usr/bin/env python3
"""Plays the role of the helper in the tests. The first argument chooses the behavior."""
import json
import sys
import time


def send(**event):
    print(json.dumps(event), flush=True)


mode = sys.argv[1] if len(sys.argv) > 1 else "success"
request = json.loads(sys.stdin.readline())
if mode == "denied":
    sys.exit(126)  # Answer of pkexec when the user closes its dialog.
if mode == "garbage":
    print("this is not JSON")
    sys.exit(3)
send(event="plan", steps=[{"text": "First step", "arguments": []}, {"text": "Second step", "arguments": []}])
send(event="step", index=0)
send(event="progress", fraction=0.5, speed=1e6)
if mode == "wait":
    sys.stdin.read()  # Until the cancellation.
    send(event="finished", success=False, code=10, error={"text": "The operation was cancelled.", "arguments": []}, details="")
    sys.exit(1)
send(event="message", text={"text": "A note about %1", "arguments": ["the drive"]})
send(event="step", index=1)
if mode == "failure":
    send(event="finished", success=False, code=2, error={"text": "Writing failed.", "arguments": []}, details="Input/output error")
    sys.exit(1)
if mode == "slow":
    time.sleep(0.3)
send(event="finished", success=True, data={"operation": request["operation"], "verified": True, "readSpeed": 1.5e8})
