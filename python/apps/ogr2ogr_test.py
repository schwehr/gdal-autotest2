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
"""Tests the ogr2ogr command line application."""

import os
import subprocess

from absl import flags

from google3.pyglib import resources
from google3.testing.pybase import googletest

FLAGS = flags.FLAGS


class Ogr2OgrTest(googletest.TestCase):

  def setUp(self):
    super().setUp()
    self.ogr2ogr = os.path.join(resources.GetARootDirWithAllResources(),
                                'google3/third_party/gdal/ogr2ogr')

  def testHelp(self):
    cmd = [self.ogr2ogr, '--help']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Advanced geometry and SRS related options', result)

  def testLongUsage(self):
    cmd = [self.ogr2ogr, '--long-usage']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Output dataset', result)
    self.assertIn('Disable copying of metadata', result)

  def testHelpGeneral(self):
    cmd = [self.ogr2ogr, '--help-general']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('license', result)

  def testFormats(self):
    cmd = [self.ogr2ogr, '--formats']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('MapInfo', result)

  def testFormatDetails(self):
    cmd = [self.ogr2ogr, '--format', 'GeoJSON']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('GeoJSON', result)

  def testVersion(self):
    cmd = [self.ogr2ogr, '--version']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('released', result)

  def testGeoJsonToGeoJson(self):
    dst_file = os.path.join(FLAGS.test_tmpdir, 'OGRGeoJSON.geojson')
    cmd = [
        self.ogr2ogr, '-f', 'GeoJSON', dst_file,
        '{"type": "Point","coordinates": [1, 2]}'
    ]
    output = subprocess.check_output(cmd).decode()
    self.assertEqual('', output)
    with open(dst_file) as f:
      result = f.read()
    self.assertIn('FeatureCollection', result)
    self.assertIn('crs', result)
    self.assertIn('geometry', result)
    self.assertIn('1.0, 2.0', result)

    cmd = [
        self.ogr2ogr, '-append', '-f', 'GeoJSON', dst_file,
        '{"type": "Point","coordinates": [3, 4]}'
    ]
    output = subprocess.check_output(cmd).decode()
    self.assertEqual('', output)
    with open(dst_file) as f:
      result = f.read()
    self.assertIn('1.0, 2.0', result)
    self.assertIn('3.0, 4.0', result)

    # GeoJSON does not support overwrite.
    cmd = [
        self.ogr2ogr, '-overwrite', '-f', 'GeoJSON', dst_file,
        '{"type": "Point","coordinates": [5, 6]}'
    ]
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(1, e.returncode)
      self.assertIn('', e.output.decode())
    self.assertTrue(raised)
    with open(dst_file) as f:
      result = f.read()
    self.assertIn('1.0, 2.0', result)
    self.assertIn('3.0, 4.0', result)
    self.assertNotIn('5.0, 6.0', result)

  def testGeoJsonBadDestination(self):
    cmd = [
        self.ogr2ogr, '-f', 'GeoJSON', '/does/not/exist',
        '{"type": "Point","coordinates": [5, 6]}'
    ]
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(1, e.returncode)
      self.assertIn('', e.output.decode())
    self.assertTrue(raised)

  def testGeoJsonBadSource(self):
    dst_file = os.path.join(FLAGS.test_tmpdir, 'bad.geojson')
    cmd = [self.ogr2ogr, '-f', 'GeoJSON', dst_file, '/does/not/exist']
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(1, e.returncode)
      self.assertIn('', e.output.decode())
    self.assertTrue(raised)


# TODO(schwehr): Add more tests


if __name__ == '__main__':
  googletest.main()
