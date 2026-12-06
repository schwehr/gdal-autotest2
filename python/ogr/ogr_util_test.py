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

"""Tests for ogr_util.py."""

import os

from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python import gdaltest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util


class OgrUtilTest(gdaltest.TestCase):

  def setUp(self):
    super().setUp()

    gcore_util.SetupTestEnv()

  def testFindFile(self):
    filepath = ogr_util.GetTestFilePath('point.kml')
    self.assertTrue(os.path.isfile(filepath))


if __name__ == '__main__':
  googletest.main()
