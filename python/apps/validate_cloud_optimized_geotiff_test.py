# Copyright 2018 Google Inc. All Rights Reserved.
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
"""Tests the validate_cloud_optimized_geotiff command line application.

See also:
- https://cogeo.org/
- https://github.com/cogeotiff/cog-spec/blob/master/spec.md
- https://github.com/OSGeo/gdal/blob/master/gdal/swig/python/samples/validate_cloud_optimized_geotiff.py
- https://github.com/OSGeo/gdal/blob/master/autotest/gcore/cog.py
- https://github.com/OSGeo/gdal/blob/master/autotest/gcore/tiff_write.py
"""

import os
import subprocess

from absl import flags

from google3.pyglib import resources
from google3.testing.pybase import googletest

FLAGS = flags.FLAGS


class ValidateCloudOptimizedGeotiffTest(googletest.TestCase):

  def setUp(self):
    super().setUp()
    self.validate_cmd = os.path.join(
        resources.GetARootDirWithAllResources(),
        'google3/third_party/gdal/validate_cloud_optimized_geotiff')

    # TODO(schwehr): Move this to an apps_util.py.
    self.test_data_path = os.path.join(
        FLAGS.test_srcdir,
        'google3/third_party/gdal/autotest2/python/apps/testdata/cogeo')

  def testHelp(self):
    # Note that options other than -q and the filename always report a failure
    # by calling exit(1).  There is no real failure.  It's just how the user
    # gets help.
    cmd = [self.validate_cmd]
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(2, e.returncode)  # pylint: disable=g-assert-in-except
      self.assertIn('Usage', e.output.decode())
    self.assertTrue(raised)

    cmd = [self.validate_cmd, '-']
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(2, e.returncode)  # pylint: disable=g-assert-in-except
      self.assertIn('Usage', e.output.decode())
    self.assertTrue(raised)

  def testMissingFile(self):
    filepath = os.path.join(self.test_data_path, '/does/not/exist.tif')
    cmd = [self.validate_cmd, filepath]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.PIPE)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(1, e.returncode)  # pylint: disable=g-assert-in-except
      output = e.stderr.decode()
      self.assertIn('No such file', output)
    self.assertTrue(raised)

  def testMissingTilesOverviews(self):
    # Overviews are now optional.
    filepath = os.path.join(self.test_data_path, '1.tif')
    cmd = [self.validate_cmd, filepath]
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(1, e.returncode)  # pylint: disable=g-assert-in-except
      output = e.output.decode()
      self.assertIn('is not tiled', output)
    self.assertTrue(raised)

  def testOverviews(self):
    # Overviews are now optional.
    filepath = os.path.join(self.test_data_path, '2-tiled-lzw.tif')
    cmd = [self.validate_cmd, filepath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn(' recommended to include internal overviews', result)

  def testBadOverviewOrder(self):
    filepath = os.path.join(self.test_data_path, '3-overviews.tif')
    cmd = [self.validate_cmd, filepath]
    raised = False
    try:
      subprocess.check_output(cmd)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(1, e.returncode)  # pylint: disable=g-assert-in-except
      output = e.output.decode()
      self.assertNotIn('is not tiled', output)
      self.assertNotIn('has no overviews', output)
      self.assertIn('should be after', output)
    self.assertTrue(raised)

  def testCogeoFile(self):
    filepath = os.path.join(self.test_data_path, '4-cogeo.tif')
    cmd = [self.validate_cmd, filepath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('is a valid', result)

    # Quiet mode.
    cmd = [self.validate_cmd, '-q', filepath]
    result = subprocess.check_output(cmd).decode()
    self.assertEqual('', result)


if __name__ == '__main__':
  googletest.main()
