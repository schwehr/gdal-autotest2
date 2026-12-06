# Copyright 2015 Google Inc. All Rights Reserved.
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

"""Tests the gdal2tiles commandline application.

https://github.com/OSGeo/gdal/blob/master/autotest/pyscripts/test_gdal2tiles.py
"""

import os
import subprocess
import tempfile
import unittest

from osgeo import gdal

from google3.pyglib import resources
from google3.third_party.gdal.autotest2.python.gcore import gcore_util


class Gdal2tilesTest(unittest.TestCase):

  def setUp(self):
    super().setUp()
    self.binary = os.path.join(
        resources.GetARootDirWithAllResources(),
        'google3/third_party/gdal/gdal2tiles',
    )

  def testVersion(self):
    result = subprocess.run(
        [self.binary, '--version'],
        capture_output=True,
        text=True,
        check=True,
    )
    self.assertRegex(result.stdout.strip(), r'^GDAL \d+\.\d+')

  def testWithSingleTiff(self):
    input_path = gcore_util.GetTestFilePath('byte.tif')
    with tempfile.TemporaryDirectory() as output_dir:
      cmd = [self.binary, '-z', '10-11', input_path, output_dir]
      subprocess.check_call(cmd)

      base_tile = os.path.join(output_dir, '11', '354', '1229.png')
      overview_tile = os.path.join(output_dir, '10', '177', '614.png')
      self.assertTrue(os.path.exists(base_tile))
      self.assertTrue(os.path.exists(overview_tile))
      self.assertTrue(
          os.path.exists(os.path.join(output_dir, 'tilemapresource.xml'))
      )
      with gdal.Open(base_tile) as ds:
        self.assertIsNotNone(ds)
        self.assertEqual(ds.RasterXSize, 256)
        self.assertEqual(ds.RasterYSize, 256)

  def testMultiProcess(self):
    input_path = gcore_util.GetTestFilePath('byte.tif')
    with tempfile.TemporaryDirectory() as output_dir:
      cmd = [
          self.binary,
          '--processes=2',
          '-z',
          '10-11',
          input_path,
          output_dir,
      ]
      subprocess.check_call(cmd)

      self.assertTrue(
          os.path.exists(os.path.join(output_dir, '11', '354', '1229.png'))
      )
      self.assertTrue(
          os.path.exists(os.path.join(output_dir, '10', '177', '614.png'))
      )

  def testMissingInputFailsWithoutUseExceptionsWarning(self):
    with tempfile.TemporaryDirectory() as output_dir:
      missing_path = os.path.join(output_dir, 'does_not_exist.tif')
      result = subprocess.run(
          [self.binary, missing_path, output_dir],
          capture_output=True,
          text=True,
          check=False,
      )
      self.assertNotEqual(result.returncode, 0)
      self.assertNotIn('FutureWarning', result.stderr)


if __name__ == '__main__':
  unittest.main()
