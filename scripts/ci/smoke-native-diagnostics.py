#!/usr/bin/env python3
"""Regression cases for the native diagnostic gate without a compiler dependency."""

import io
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'ide'))
import lint_report as gate


class GateTest(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(gate.lines.cache_clear)
        old = gate.ROOT, gate.BASELINES
        self.addCleanup(setattr, gate, 'ROOT', old[0])
        self.addCleanup(setattr, gate, 'BASELINES', old[1])
        gate.ROOT = Path(temp.name)
        gate.BASELINES = gate.ROOT / 'baselines'
        gate.BASELINES.mkdir()
        self.source = gate.ROOT / 'source/core/owner.cpp'
        self.source.parent.mkdir(parents=True)
        self.source.write_text('consume(std::move(data));\nread(data);\n')
        self.summary = gate.ROOT / 'summary.md'
        self.move = dict(check='bugprone-use-after-move', message='data moved',
                         file=str(self.source), line=2, compilerError=False, error=False,
                         notes=[dict(file=str(self.source), line=1)])
        self.report = dict(full=True, completed=True, interrupted=False, unsaved=False,
                           failedTus=0, checkedTus=3, exitCode=1, findings=[self.move],
                           units=['source/core/owner.cpp'])
        self.enterContext(redirect_stdout(io.StringIO()))

    def test_shifted_use_still_matches_but_changed_origin_does_not(self):
        gate.refresh(self.report, [self.move['check']])
        self.source.write_text('\nconsume(std::move(data));\nread(data);\n')
        gate.lines.cache_clear()
        self.move['line'] += 1
        self.move['notes'][0]['line'] += 1
        gate.compare(self.report, 1, self.summary)
        self.source.write_text('\nqueue(std::move(data));\nread(data);\n')
        gate.lines.cache_clear()
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 1, self.summary)

    def test_duplicate_and_per_rule_refresh(self):
        gate.refresh(self.report, [self.move['check']])
        warning = dict(self.move, check='performance-unnecessary-value-param')
        self.report['findings'].append(warning)
        gate.compare(self.report, 1, self.summary)
        self.assertIn('warning | 1 | 1', self.summary.read_text())
        self.report['findings'].append(self.move)
        gate.refresh(self.report, [warning['check']])
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 1, self.summary)
        self.assertIn('error | 2 | 1', self.summary.read_text())

    def test_partial_scan_never_claims_resolution(self):
        gate.refresh(self.report, [self.move['check']])
        self.report['findings'] = []
        gate.compare(dict(self.report, full=False), 3, self.summary)
        self.assertIn('error | 0 | 0 | —', self.summary.read_text())
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 3, self.summary)

    def test_binding_parameters_are_classified_independently(self):
        self.source.write_text('void stat(std::shared_ptr<Entity> entity, String name);\\n')
        check = 'performance-unnecessary-value-param'
        entity = dict(self.move, line=1, check=check, message="parameter of type 'std::shared_ptr<Entity>'")
        name = dict(entity, message="parameter of type 'String'")
        self.assertEqual(gate.category(check, entity), 'ownership')
        self.assertEqual(gate.category(check, name), 'copy')

    def test_rejects_incomplete_reports(self):
        for bad in (dict(checkedTus=2), dict(failedTus=1), dict(interrupted=True),
                    dict(completed=False), dict(unsaved=True), dict(exitCode=2),
                    dict(findings=[dict(self.move, compilerError=True)]),
                    dict(findings=[dict(self.move, file='', line=0, check='clang-tidy-config')])):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                gate.validate(self.report | bad, 3)


if __name__ == '__main__':
    unittest.main()
