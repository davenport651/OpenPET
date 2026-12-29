#!/usr/bin/env python3
"""Relay allow-list tests, focused on the plugin namespace
(firmware v3.5.1): the ONE generic pattern plugin.<id>.set/.get
(agent->device) and plugin.<id>.reply (device->agent), live-only,
so plugins never change the relay.

Run: petlink/.venv/bin/python -m unittest petlink.test_petlink_relay
     (or from petlink/: .venv/bin/python -m unittest test_petlink_relay)
"""

import asyncio
import json
import unittest

import petlink_relay as relay_mod


class FakeWs:
    def __init__(self):
        self.sent = []

    async def send(self, raw):
        self.sent.append(json.loads(raw))


def run(coro):
    return asyncio.get_event_loop().run_until_complete(coro)


class PluginNamespaceTest(unittest.TestCase):
    def setUp(self):
        self.relay = relay_mod.Relay()
        self.device = FakeWs()
        self.agent = FakeWs()
        self.relay.devices["pet-1"] = self.device
        self.relay.agents["pet-1"] = self.agent

    def agent_sends(self, obj):
        run(self.relay.on_agent_message("pet-1", obj))

    def device_sends(self, obj):
        run(self.relay.on_device_message("pet-1", obj))

    def test_get_forwarded_to_device(self):
        self.agent_sends({"type": "plugin.battles.get", "id": "r1"})
        self.assertEqual(self.device.sent,
                         [{"type": "plugin.battles.get", "id": "r1"}])
        self.assertEqual(self.agent.sent, [])

    def test_set_with_data_forwarded(self):
        msg = {"type": "plugin.alarm.set", "id": "r2",
               "data": {"wake": "07:00"}}
        self.agent_sends(msg)
        self.assertEqual(self.device.sent, [msg])

    def test_offline_gets_synthesized_reply_not_queued(self):
        del self.relay.devices["pet-1"]
        self.agent_sends({"type": "plugin.battles.get", "id": "r3"})
        self.assertEqual(self.agent.sent, [{
            "type": "plugin.battles.reply", "id": "r3",
            "ok": False, "error": "device offline"}])
        self.assertEqual(self.relay.pending, {})  # never queued

    def test_reply_forwarded_to_agent(self):
        msg = {"type": "plugin.battles.reply", "id": "r1",
               "ok": True, "data": {"level": 1}}
        self.device_sends(msg)
        self.assertEqual(self.agent.sent, [msg])

    def test_core_verbs_cannot_be_claimed(self):
        # A plugin-shaped type can never spell a core verb, and
        # core verbs from the wrong direction still drop.
        # Note: "plugin.mood.set" is NOT in this list - it is a
        # plugin whose id is "mood", routed to that plugin only;
        # it can never reach the core mood.set handler.
        for bad in ("plugin.approval.request",
                    "plugin.battles.reply",      # reply is device-only
                    "plugin.Battles.get",        # id charset
                    "plugin.9lives.get",         # must start [a-z]
                    "plugin." + "a" * 25 + ".get",  # id too long
                    "plugin.battles.delete",     # only set/get
                    "plugin..get", "plugin.battles.get.extra"):
            self.agent_sends({"type": bad, "id": "r"})
        self.assertEqual(self.device.sent, [])
        self.assertEqual(self.agent.sent, [])

    def test_malformed_payloads_dropped(self):
        for bad in ({"type": "plugin.battles.get"},               # no id
                    {"type": "plugin.battles.get", "id": ""},
                    {"type": "plugin.battles.get", "id": "x" * 65},
                    {"type": "plugin.battles.set", "id": "r",
                     "data": [1, 2]},                              # not object
                    {"type": "plugin.battles.set", "id": "r",
                     "data": "wake=7"}):
            self.agent_sends(bad)
        self.assertEqual(self.device.sent, [])

    def test_malformed_replies_dropped(self):
        for bad in ({"type": "plugin.battles.reply", "id": "r"},  # no ok
                    {"type": "plugin.battles.reply", "id": "r",
                     "ok": "yes"},
                    {"type": "plugin.battles.get", "id": "r",
                     "ok": True}):  # get is agent-only
            self.device_sends(bad)
        self.assertEqual(self.agent.sent, [])

    def test_existing_allowlist_unchanged(self):
        self.agent_sends({"type": "mood.set", "id": "m",
                          "mood": "happy", "hold_s": 60})
        self.device_sends({"type": "heartbeat", "mood": "happy"})
        self.assertEqual(len(self.device.sent), 1)
        self.assertEqual(len(self.agent.sent), 1)
        # Unknown types still drop in both directions.
        self.agent_sends({"type": "shell.exec", "id": "x"})
        self.device_sends({"type": "mood.set", "id": "x"})
        self.assertEqual(len(self.device.sent), 1)
        self.assertEqual(len(self.agent.sent), 1)



class PresenceAndDeadMoodTest(unittest.TestCase):
    """v3.5.2: relay-originated agent.presence + dead not pushable."""

    def setUp(self):
        self.relay = relay_mod.Relay()
        self.device = FakeWs()
        self.agent = FakeWs()
        self.relay.devices["pet-1"] = self.device
        self.relay.agents["pet-1"] = self.agent

    def test_notify_presence_online(self):
        run(self.relay.notify_presence("pet-1"))
        self.assertEqual(self.device.sent,
                         [{"type": "agent.presence", "online": True}])

    def test_notify_presence_offline(self):
        del self.relay.agents["pet-1"]
        run(self.relay.notify_presence("pet-1"))
        self.assertEqual(self.device.sent,
                         [{"type": "agent.presence", "online": False}])

    def test_agent_cannot_forge_presence(self):
        run(self.relay.on_agent_message(
            "pet-1", {"type": "agent.presence", "online": True}))
        self.assertEqual(self.device.sent, [])

    def test_device_cannot_forge_presence(self):
        run(self.relay.on_device_message(
            "pet-1", {"type": "agent.presence", "online": False}))
        self.assertEqual(self.agent.sent, [])

    def test_mood_set_dead_dropped_not_queued(self):
        run(self.relay.on_agent_message(
            "pet-1", {"type": "mood.set", "mood": "dead", "id": "x"}))
        self.assertEqual(self.device.sent, [])
        del self.relay.devices["pet-1"]
        run(self.relay.on_agent_message(
            "pet-1", {"type": "mood.set", "mood": "dead", "id": "y"}))
        self.assertNotIn("pet-1", self.relay.pending)

    def test_mood_set_unknown_dropped_working_forwarded(self):
        run(self.relay.on_agent_message(
            "pet-1", {"type": "mood.set", "mood": "bogus", "id": "x"}))
        self.assertEqual(self.device.sent, [])
        msg = {"type": "mood.set", "mood": "working", "id": "w"}
        run(self.relay.on_agent_message("pet-1", msg))
        self.assertEqual(self.device.sent, [msg])


if __name__ == "__main__":
    unittest.main()
