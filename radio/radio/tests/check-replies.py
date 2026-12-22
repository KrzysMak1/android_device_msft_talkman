#!/usr/bin/env python3
"""Static check: requests that rild (IRadio 1.1) cannot take are answered.

A request that returns without a response stays pending in RILJ. This reads
Radio.cpp; it does not build or run the wrapper.
"""
import re
from pathlib import Path

SOURCE = (Path(__file__).resolve().parents[1] / "Radio.cpp").read_text()
NEED_REPLY = (
    "setSimCardPower_1_1", "startNetworkScan_1_2", "setSignalStrengthReportingCriteria",
    "setLinkCapacityReportingCriteria", "setSystemSelectionChannels", "enableModem",
    "getModemStackStatus", "setDataProfile_1_4", "setAllowedCarriers_1_4",
)
# Left unanswered: the 1.1 methods are only reached if rild is not even IRadio
# 1.1, and telephony uses setupDataCall_1_4 on this 1.4 wrapper.
NOT_REACHED = {
    "setupDataCall_1_2",
    "setCarrierInfoForImsiEncryption", "startNetworkScan", "stopNetworkScan",
    "startKeepalive", "stopKeepalive",
}


def bodies():
    return {m[1]: m[2] for m in
            re.finditer(r"^Return<void> Radio::(\w+)\((.*?)^\}", SOURCE, re.M | re.S)}


def main():
    found = bodies()
    bad = [name for name in NEED_REPLY
           if not re.search(r"replyNotSupported\(|\w+Response(_\d_\d)?\(", found.get(name, ""))]
    todo = {name for name, body in found.items() if "// TODO implement" in body
            and not re.search(r"replyNotSupported\(|Response(_\d_\d)?\(", body)}
    bad += sorted(todo - NOT_REACHED)
    if bad:
        raise SystemExit("requests without a response: " + ", ".join(bad))
    print(f"radio wrapper replies: OK ({len(NEED_REPLY)} requests)")


if __name__ == "__main__":
    main()
