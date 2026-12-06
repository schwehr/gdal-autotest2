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
"""Tests the gdaltransform command line application."""

import os
import subprocess

from google3.pyglib import resources
from google3.testing.pybase import googletest


class GdalTransformTest(googletest.TestCase):

  def setUp(self):
    super().setUp()
    self.binary = os.path.join(resources.GetARootDirWithAllResources(),
                               'google3/third_party/gdal/gdaltransform')

  def testHelp(self):
    cmd = [self.binary, '--help']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('[<srcfile> [<dstfile>]]', result)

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

# TODO(schwehr): Add more tests


if __name__ == '__main__':
  googletest.main()
