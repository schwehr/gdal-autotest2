# Copyright 2026 Google LLC
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     https://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
"""Tests the unified gdal command line application."""

import json
import os
import subprocess
import tempfile
import unittest
import zipfile

from google3.pyglib import resources


class GdalCliTest(unittest.TestCase):

  def setUp(self):
    super().setUp()
    self.binary = os.path.join(
        resources.GetARootDirWithAllResources(),
        'google3/third_party/gdal/gdal_bin',
    )

  def testVersion(self):
    result = subprocess.check_output([self.binary, '--version']).decode()
    self.assertIn('GDAL ', result)
    self.assertIn('released', result)

  def testHelp(self):
    result = subprocess.check_output([self.binary, '--help']).decode()
    self.assertIn('Usage: gdal <COMMAND> [OPTIONS]', result)
    self.assertIn('vsi:', result)
    self.assertIn('--version', result)
    self.assertIn('--drivers', result)

  def testJsonUsage(self):
    result = subprocess.check_output(
        [self.binary, 'vsi', '--json-usage']
    ).decode()
    usage = json.loads(result)
    self.assertEqual(usage['name'], 'vsi')
    self.assertEqual(usage['full_path'], ['gdal', 'vsi'])
    sub_names = [alg['name'] for alg in usage.get('sub_algorithms', [])]
    self.assertCountEqual(
        sub_names, ['copy', 'delete', 'list', 'move', 'sozip', 'sync']
    )

  def testDriversJson(self):
    result = subprocess.check_output([self.binary, '--drivers']).decode()
    drivers = json.loads(result)
    by_name = {drv['short_name']: drv for drv in drivers}
    self.assertIn('GTiff', by_name)
    self.assertIn('MEM', by_name)
    self.assertIn('GeoJSON', by_name)
    gtiff = by_name['GTiff']
    self.assertEqual(gtiff['long_name'], 'GeoTIFF')
    self.assertIn('raster', gtiff['scopes'])
    self.assertIn('open', gtiff['capabilities'])

  def testFormatFlag(self):
    result = subprocess.check_output(
        [self.binary, '--format', 'GTiff']
    ).decode()
    self.assertIn('Short Name: GTiff', result)
    self.assertIn('Long Name: GeoTIFF', result)

  def testConfigOptionsInStdin(self):
    stdin_payload = b'--config\nGDAL_SKIP=GTiff%20PNG\nEND_CONFIG\n'
    result = subprocess.check_output(
        [self.binary, '--config-options-in-stdin', '--formats', '-json'],
        input=stdin_payload,
    ).decode()
    drivers = json.loads(result)
    short_names = {drv['short_name'] for drv in drivers}
    self.assertNotIn('GTiff', short_names)
    self.assertNotIn('PNG', short_names)
    self.assertIn('MEM', short_names)

  def testCompletion(self):
    result = subprocess.check_output(
        [self.binary, 'completion', 'gdal', 'last_word_is_complete=false']
    ).decode()
    self.assertIn('vsi', result.split())

    config_comp = subprocess.check_output([
        self.binary,
        'completion',
        'gdal',
        '--config',
        'last_word_is_complete=true',
    ]).decode()
    self.assertIn('CPL_DEBUG=', config_comp.split())

    prev_cur = subprocess.check_output(
        [self.binary, 'completion', 'gdal', 'vsi', 'prev=vsi', 'cur=vsi']
    ).decode()
    self.assertIn('list', prev_cur.split())

  def testVsiSubcommands(self):
    help_out = subprocess.check_output([self.binary, 'vsi', '--help']).decode()
    for subcmd in ('copy:', 'delete:', 'list:', 'move:', 'sozip:', 'sync:'):
      self.assertIn(subcmd, help_out)

    with tempfile.TemporaryDirectory() as tempdir:
      src_path = os.path.join(tempdir, 'hello.txt')
      copied_path = os.path.join(tempdir, 'copied.txt')
      moved_path = os.path.join(tempdir, 'moved.txt')
      zip_path = os.path.join(tempdir, 'archive.zip')
      sync_dir = os.path.join(tempdir, 'synced')

      expected_content = 'hello gdal cli\n' * 32
      with open(src_path, 'w', encoding='utf-8') as f:
        f.write(expected_content)

      subprocess.check_call([self.binary, 'vsi', 'copy', src_path, copied_path])
      with open(copied_path, 'r', encoding='utf-8') as f:
        self.assertEqual(f.read(), expected_content)

      subprocess.check_call([self.binary, 'vsi', 'move', copied_path, moved_path])
      self.assertFalse(os.path.exists(copied_path))
      with open(moved_path, 'r', encoding='utf-8') as f:
        self.assertEqual(f.read(), expected_content)

      list_out = subprocess.check_output(
          [self.binary, 'vsi', 'list', '--format', 'json', tempdir]
      ).decode()
      entries = json.loads(list_out)
      self.assertCountEqual(entries, ['hello.txt', 'moved.txt'])

      os.makedirs(sync_dir)
      subprocess.check_call([self.binary, 'vsi', 'sync', src_path, sync_dir])
      with open(os.path.join(sync_dir, 'hello.txt'), 'r', encoding='utf-8') as f:
        self.assertEqual(f.read(), expected_content)

      subprocess.check_call([
          self.binary,
          'vsi',
          'sozip',
          'create',
          '-j',
          '--enable-sozip=yes',
          '--sozip-chunk-size=128',
          src_path,
          zip_path,
      ])
      self.assertTrue(os.path.exists(zip_path))
      with zipfile.ZipFile(zip_path, 'r') as zf:
        self.assertEqual(zf.read('hello.txt').decode('utf-8'), expected_content)

      sozip_list = subprocess.check_output(
          [self.binary, 'vsi', 'sozip', 'list', zip_path]
      ).decode()
      self.assertIn('hello.txt', sozip_list)
      self.assertIn('128 bytes', sozip_list)

      sozip_validate = subprocess.check_output(
          [self.binary, 'vsi', 'sozip', 'validate', zip_path]
      ).decode()
      self.assertIn('contains 1 SOZip-enabled file(s)', sozip_validate)

      subprocess.check_call([self.binary, 'vsi', 'delete', moved_path])
      self.assertFalse(os.path.exists(moved_path))

  def testInvalidSubcommandFails(self):
    with self.assertRaises(subprocess.CalledProcessError) as ctx:
      subprocess.check_output(
          [self.binary, 'nonexistent_subcommand'], stderr=subprocess.PIPE
      )
    self.assertEqual(ctx.exception.returncode, 1)
    self.assertIn(
        'Usage: gdal <COMMAND> [OPTIONS]', ctx.exception.stderr.decode()
    )

    with self.assertRaises(subprocess.CalledProcessError) as typo_ctx:
      subprocess.check_output([self.binary, 'vsj'], stderr=subprocess.PIPE)
    self.assertEqual(typo_ctx.exception.returncode, 1)
    self.assertIn("Do you mean 'vsi'?", typo_ctx.exception.stderr.decode())


if __name__ == '__main__':
  unittest.main()
