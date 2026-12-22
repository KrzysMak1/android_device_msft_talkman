"""Every ifeq/ifdef in the product makefiles has its endif, and the options of
one feature do not end up nested inside another one's."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
OPEN = re.compile(r'\s*(ifeq|ifneq|ifdef|ifndef)\b(.*)')
CLOSE = re.compile(r'\s*endif\b')


def problems(text):
    stack, found = [], []
    for number, line in enumerate(text.splitlines(), 1):
        match = OPEN.match(line)
        if match:
            option = re.search(r'\bTALKMAN_\w+', match.group(2))
            option = option.group() if option else None
            outer = [name for _, name in stack if name and name != option]
            if option and outer:
                found.append('line %d: %s inside %s' % (number, option, outer[-1]))
            stack.append((number, option))
        elif CLOSE.match(line):
            if not stack:
                found.append('line %d: endif without if' % number)
            else:
                stack.pop()
    return found + ['line %d: no endif' % number for number, _ in stack]


class Conditionals(unittest.TestCase):
    def test_makefiles(self):
        files = sorted(ROOT.glob('*.mk')) + sorted(ROOT.glob('display/*.mk'))
        self.assertTrue(files)
        for path in files:
            self.assertEqual(problems(path.read_text()), [], path.name)

    def test_lost_endif_is_found(self):
        self.assertTrue(problems('ifeq ($(TALKMAN_A),true)\nifeq ($(TALKMAN_B),true)\nendif\n'))


if __name__ == '__main__':
    unittest.main()
