"""Check the actual generated init predicates and literal values."""
import json
import re
import subprocess
import sys

rc = subprocess.check_output([sys.executable, "country.py"], text=True)
rules = re.findall(r"^on load_bpf_programs && property:persist\.sys\.talkman\.wifi_country=(.*)\n"
                   r"    setprop ro\.boot\.wificountrycode (.*)\n"
                   r"    setprop sys\.talkman\.wifi_default_set 1$", rc, re.M)
codes = dict(rules)
with open("/usr/share/iso-codes/json/iso_3166-1.json") as f:
    iso = {row["alpha_2"] for row in json.load(f)["3166-1"]}
assert len(codes) == len(rules) == 4 * len(iso)
assert set(codes.values()) == iso
assert all(k.isascii() and k.upper() == v for k, v in rules)
for bad in ("", "00", "2G", "ZZ", "EU", "UK", "PŁ", "pl ", "PL\n", "P", "POL", "*", "us;id"):
    assert bad not in codes
assert codes["pL"] == "PL" and codes["US"] == "US"
fallbacks = re.findall(r"^on zygote-start && property:ro\.boot\.hardware\.sku=(\S+) "
                       r"&& property:ro\.boot\.wificountrycode=\n"
                       r"    setprop ro\.boot\.wificountrycode (\S+)$", rc, re.M)
assert dict(fallbacks) == {"RM-1105": "US", "RM-1104": "00", "RM-1108": "00"}
assert rc.count("setprop ro.boot.wificountrycode ") == len(codes) + len(fallbacks)
print("PASS", len(iso), "ISO countries,", len(codes), "exact matches, invalid inputs ignored")
