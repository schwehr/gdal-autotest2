# Copyright 2014 Google Inc. All Rights Reserved.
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

"""Tests the gdalinfo command line application."""

import os
import subprocess

from google3.pyglib import resources
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util


class GdalinfoTest(googletest.TestCase):

  def testTiff(self):
    filepath = gcore_util.GetTestFilePath('utmsmall.tif')
    gdalinfo = os.path.join(
        resources.GetARootDirWithAllResources(),
        'google3/third_party/gdal/gdalinfo')
    cmd = [gdalinfo, filepath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('GTiff/GeoTIFF', result)
    self.assertIn('NAD27', result)
    self.assertIn('26711', result)
    self.assertIn('440720', result)
    self.assertIn('60', result)
    self.assertIn('Area', result)
    self.assertIn('BAND', result)
    self.assertIn('117d38', result)
    self.assertIn('Band 1', result)
    self.assertIn('Byte', result)
    self.assertIn('Gray', result)

    cmd = [gdalinfo, '-mm', filepath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Computed', result)
    computed = [line for line in result.split('\n') if 'Computed' in line][0]
    computed_min, computed_max = (
        float(s) for s in computed.split('=')[1].split(',')
    )
    self.assertAlmostEqual(computed_min, 0.0)
    self.assertAlmostEqual(computed_max, 255.0)

    cmd = [gdalinfo, '-stats', filepath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('STATISTICS_MAXIMUM=255', result)
    self.assertIn('STATISTICS_MINIMUM=0', result)
    self.assertIn('STATISTICS_MEAN', result)
    self.assertIn('STATISTICS_STDDEV', result)

    mean_line = [line for line in result.split('\n') if 'MEAN' in line][0]
    mean = [float(s) for s in mean_line.split('=')[1].split(',')][0]
    self.assertAlmostEqual(mean, 154.6212)

    stddev_line = [line for line in result.split('\n') if 'STDDEV' in line][0]
    stddev = [float(s) for s in stddev_line.split('=')[1].split(',')][0]
    self.assertAlmostEqual(stddev, 54.250980733624)

# Add more tests:
# TODO(schwehr): test_gdalinfo_1
# TODO(schwehr): test_gdalinfo_2
# TODO(schwehr): test_gdalinfo_3
# TODO(schwehr): test_gdalinfo_4
# TODO(schwehr): test_gdalinfo_5
# TODO(schwehr): test_gdalinfo_6
# TODO(schwehr): test_gdalinfo_7
# TODO(schwehr): test_gdalinfo_8
# TODO(schwehr): test_gdalinfo_9
# TODO(schwehr): test_gdalinfo_10
# TODO(schwehr): test_gdalinfo_11
# TODO(schwehr): test_gdalinfo_12
# TODO(schwehr): test_gdalinfo_13
# TODO(schwehr): test_gdalinfo_14
# TODO(schwehr): test_gdalinfo_15
# TODO(schwehr): test_gdalinfo_16
# TODO(schwehr): test_gdalinfo_17
# TODO(schwehr): test_gdalinfo_18
# TODO(schwehr): test_gdalinfo_19
# TODO(schwehr): test_gdalinfo_20
# TODO(schwehr): test_gdalinfo_21
# TODO(schwehr): test_gdalinfo_22
# TODO(schwehr): test_gdalinfo_23
# TODO(schwehr): test_gdalinfo_24
# TODO(schwehr): test_gdalinfo_25
# TODO(schwehr): test_gdalinfo_26
# TODO(schwehr): test_gdalinfo_27
# TODO(schwehr): test_gdalinfo_28
# TODO(schwehr): test_gdalinfo_29
# TODO(schwehr): test_gdalinfo_30
# TODO(schwehr): test_gdalinfo_31
# TODO(schwehr): test_gdalinfo_stats
# TODO(schwehr): test_gdalinfo_33
# TODO(schwehr): test_gdalinfo_34
# TODO(schwehr): test_gdalinfo_35
# TODO(schwehr): test_gdalinfo_36
# TODO(schwehr): test_gdalinfo_37
# TODO(schwehr): test_gdalinfo_38
# TODO(schwehr): test_gdalinfo_39
# TODO(schwehr): test_gdalinfo_40
# TODO(schwehr): test_gdalinfo_if_option
# TODO(schwehr): test_gdalinfo_stac_json
# TODO(schwehr): test_gdalinfo_stac_eo_bands

if __name__ == '__main__':
  googletest.main()
