# Copyright 2017 Google Inc. All Rights Reserved.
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
"""Tests the gdalsrsinfo command line application.

https://github.com/OSGeo/gdal/blob/master/autotest/utilities/test_gdalsrsinfo.py
"""

import os
import subprocess

from google3.pyglib import resources
from google3.testing.pybase import googletest


class GdalSrsInfoTest(googletest.TestCase):

  def setUp(self):
    super().setUp()
    self.binary = os.path.join(resources.GetARootDirWithAllResources(),
                               'google3/third_party/gdal/gdalsrsinfo')

  def testHelp(self):
    cmd = [self.binary, '-h']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('srs_def', result)
    self.assertIn('WKT', result)

  def testHelpGeneral(self):
    cmd = [self.binary, '--help-general']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('license', result)

  def testFormats(self):
    cmd = [self.binary, '--formats']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('GRIB', result)

  def testFormatDetails(self):
    cmd = [self.binary, '--format', 'GRIB']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('GRIdded Binary', result)

  def testVersion(self):
    cmd = [self.binary, '--version']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('released', result)

  def testBogus(self):
    cmd = [self.binary, 'junk']
    with self.assertRaisesRegex(subprocess.CalledProcessError, '') as context:
      subprocess.check_output(cmd, stderr=subprocess.PIPE)
    exception = context.exception
    self.assertEqual(1, exception.returncode)
    self.assertIn(b'failed to load SRS definition from junk', exception.stderr)

  def testEPSG4326(self):
    cmd = [self.binary, 'EPSG:4326']
    output = subprocess.check_output(cmd).decode()
    self.assertIn('"WGS 84"', output)

  def testEPSG4326Proj4(self):
    cmd = [self.binary, '-o', 'proj4', 'EPSG:4326']
    output = subprocess.check_output(cmd).decode()
    self.assertIn('+proj=longlat +datum=WGS84 +no_defs', output)

  def testEPSG32719FromProj4(self):
    # Look up EPSG code with -e
    cmd = [
        self.binary, '-e',
        '+proj=utm +zone=19 +south +datum=WGS84 +units=m +no_defs'
    ]
    output = subprocess.check_output(cmd).decode()
    self.assertIn('EPSG:32719', output)
    self.assertIn('PROJ.4', output)
    self.assertIn('WGS 84 / UTM zone 19S', output)
    self.assertIn('metre', output)  # UNIT


# TODO(schwehr): Add more tests

if __name__ == '__main__':
  googletest.main()
