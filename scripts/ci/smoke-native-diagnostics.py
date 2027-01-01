#!/usr/bin/env python3
"""Regression cases for the native diagnostic gate without a compiler dependency."""

import io
import json
import os
import subprocess
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'ide'))
import lint_report as gate
import lint_artifact as artifact
import lint_scope as scope


class ScopeTest(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(setattr, scope, 'ROOT', scope.ROOT)
        scope.ROOT = Path(temp.name)
        # A hook may have exported a real repository's index or object directory.
        for key in list(os.environ):
            if key.startswith('GIT_'):
                self.addCleanup(os.environ.__setitem__, key, os.environ.pop(key))
        self.addCleanup(os.environ.pop, 'GIT_CONFIG_GLOBAL')
        os.environ['GIT_CONFIG_GLOBAL'] = os.devnull
        self.git('init', '-q', '--template=')
        self.git('config', 'user.name', 'Scope Test')
        self.git('config', 'user.email', 'scope@example.invalid')
        self.source = scope.ROOT / 'source'
        self.source.mkdir()
        (scope.ROOT / '.gitignore').write_text('ignored.cpp\n')
        (self.source / 'a.cpp').write_text('int a;\n')
        (self.source / 'b.cpp').write_text('int b;\n')
        self.git('add', '.')
        self.git('commit', '-qm', 'fixture')

    def git(self, *args):
        subprocess.run(['git', *args], cwd=scope.ROOT, check=True)

    def test_worktree_and_commit_range_are_disjoint(self):
        (self.source / 'committed.cpp').write_text('int c;\n')
        self.git('add', '.')
        self.git('commit', '-qm', 'second fixture')
        (self.source / 'ignored.cpp').touch()
        (scope.ROOT / 'README.md').touch()
        self.assertEqual(scope.select_units([], ':worktree'), set())
        (self.source / 'a.cpp').write_text('int x;\n')
        self.git('add', '.')
        (self.source / 'b.cpp').write_text('int y;\n')
        (self.source / 'new file.cppm').touch()
        self.assertEqual(scope._changed_units(':worktree'),
                         {self.source / name for name in ('a.cpp', 'b.cpp', 'new file.cppm')})
        self.assertEqual(scope._changed_units('HEAD^'), {self.source / 'committed.cpp'})
        self.assertEqual(scope.select_units([], 'HEAD'), set())
        self.assertIsNone(scope.select_units([], None))
        self.assertIsNone(scope.select_units([], ':worktree'))  # missing from CDB

    def test_worktree_falls_back_for_unknown_inputs_and_deletions(self):
        config = scope.ROOT / 'CMakeLists.txt'
        config.touch()
        self.assertIsNone(scope._changed_units(':worktree'))
        config.unlink()
        (self.source / 'a.cpp').rename(self.source / 'renamed.cpp')
        self.assertIsNone(scope._changed_units(':worktree'))
        self.git('add', '-A')
        self.assertIsNone(scope._changed_units(':worktree'))
        self.assertEqual(scope._changed_units('HEAD'), set())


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

    def test_trusted_default_branch_runs_only(self):
        run = dict(event='schedule', head_branch='main', conclusion='success',
                   head_repository={'full_name': 'org/project'})
        for event in ('schedule', 'workflow_dispatch'):
            self.assertTrue(artifact.trusted_run(dict(run, event=event), 'org/project', 'main'))
        for change in (dict(event='pull_request'), dict(head_branch='topic'),
                       dict(conclusion='failure'), dict(head_repository=None),
                       dict(head_repository={'full_name': 'fork/project'})):
            self.assertFalse(artifact.trusted_run(run | change, 'org/project', 'main'))

    def test_ci_without_compatible_artifact_never_calls_old_warnings_new(self):
        for key in ('SOURCE', 'DOWNLOAD'):
            self.addCleanup(setattr, artifact, key, getattr(artifact, key))
            setattr(artifact, key, gate.ROOT / key)
        warning = dict(self.move, check='performance-unnecessary-value-param')
        report = dict(self.report, full=False, findings=[warning, warning])
        inputs = dict(versions=['clang', 'clice', 'tidy'], config='current')
        origin = dict(repository='org/project', run='42', sha='a' * 40)
        checks, _ = gate.groups(dict(report, findings=[warning, self.move]))
        payload = dict(origin=origin, inputs=inputs, checks=checks)
        artifact.SOURCE.write_text(json.dumps(origin))
        for candidate in (None, '{', dict(payload, origin=dict(origin, run='41')),
                          dict(payload, inputs=dict(inputs, config='other')),
                          dict(payload, inputs=dict(inputs, versions=['older'])),
                          dict(payload, checks={'bad': {'key': -1}})):
            if candidate is not None:
                artifact.DOWNLOAD.write_text(candidate if isinstance(candidate, str) else json.dumps(candidate))
            gate.compare(report, 1, self.summary, ci_inputs=inputs)
            self.assertIn('warning | 2 | — | —', self.summary.read_text())
        artifact.DOWNLOAD.write_text(json.dumps(payload))
        gate.compare(report, 1, self.summary, ci_inputs=inputs)
        self.assertIn('warning | 2 | 1 | —', self.summary.read_text())
        # Even a matching artifact cannot grant exemptions to a blocking check.
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 1, self.summary, ci_inputs=inputs)

    def test_new_lifetime_and_correctness_errors_block_even_without_inventory(self):
        for check in ('bugprone-capturing-this-in-member-variable',
                      'cppcoreguidelines-avoid-capturing-lambda-coroutines',
                      'bugprone-misplaced-pointer-arithmetic-in-alloc',
                      'bugprone-suspicious-memset-usage', 'bugprone-optional-value-conversion',
                      'bugprone-chained-comparison', 'bugprone-suspicious-semicolon'):
            report = dict(self.report, full=False, findings=[dict(self.move, check=check)])
            with self.subTest(check=check), self.assertRaises(SystemExit):
                gate.compare(report, 1, self.summary, ci_inputs={})
        report = dict(self.report, findings=[dict(self.move, check='bugprone-return-const-ref-from-parameter')])
        gate.compare(report, 1, self.summary, ci_inputs={})

    def test_rejects_incomplete_reports(self):
        for bad in (dict(checkedTus=2), dict(failedTus=1), dict(interrupted=True),
                    dict(completed=False), dict(unsaved=True), dict(exitCode=2),
                    dict(findings=[dict(self.move, compilerError=True)]),
                    dict(findings=[dict(self.move, file='', line=0, check='clang-tidy-config')])):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                gate.validate(self.report | bad, 3)


if __name__ == '__main__':
    unittest.main()
