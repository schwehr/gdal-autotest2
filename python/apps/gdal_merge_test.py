# Copyright 2023 Google Inc. All Rights Reserved.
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
#
# This is a complete rewrite of a file licensed as follows:
#
# Copyright (c) 2010, Even Rouault <even dot rouault at spatialys.com>
#
# Permission is hereby granted, free of charge, to any person obtaining a
# copy of this software and associated documentation files (the "Software"),
# to deal in the Software without restriction, including without limitation
# the rights to use, copy, modify, merge, publish, distribute, sublicense,
# and/or sell copies of the Software, and to permit persons to whom the
# Software is furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included
# in all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
# OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
# THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
# FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
# DEALINGS IN THE SOFTWARE.


"""Tests the gdal_merge commandline application.

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/pyscripts/test_gdal_merge.py
"""

import os
import subprocess
import tempfile
import unittest

from osgeo import gdal
from osgeo import osr

from google3.pyglib import resources
from google3.third_party.gdal.autotest2.python.gcore import gcore_util


def create_sample_tiffs(tmp_dir: str) -> list[str]:
  """Creates sample tiffs.

  Args:
    tmp_dir: directory where to create sample tiff files

  Returns:
    A list of paths to sample tiffs.
  """
  drv = gdal.GetDriverByName('GTiff')
  srs = osr.SpatialReference()
  srs.SetWellKnownGeogCS('WGS84')
  wkt = srs.ExportToWkt()

  sample1_tif = os.path.join(tmp_dir, 'in1.tif')
  with drv.Create(sample1_tif, 10, 10, 1) as ds_sample1:
    ds_sample1.SetProjection(wkt)
    ds_sample1.SetGeoTransform([2, 0.1, 0, 49, 0, -0.1])
    ds_sample1.GetRasterBand(1).Fill(0)

  sample2_tif = os.path.join(tmp_dir, 'in2.tif')
  with drv.Create(sample2_tif, 10, 10, 1) as ds_sample2:
    ds_sample2.SetProjection(wkt)
    ds_sample2.SetGeoTransform([3, 0.1, 0, 49, 0, -0.1])
    ds_sample2.GetRasterBand(1).Fill(63)

  sample3_tif = os.path.join(tmp_dir, 'in3.tif')
  with drv.Create(sample3_tif, 10, 10, 1) as ds_sample3:
    ds_sample3.SetProjection(wkt)
    ds_sample3.SetGeoTransform([2, 0.1, 0, 48, 0, -0.1])
    ds_sample3.GetRasterBand(1).Fill(127)

  sample4_tif = os.path.join(tmp_dir, 'in4.tif')
  with drv.Create(sample4_tif, 10, 10, 1) as ds_sample4:
    ds_sample4.SetProjection(wkt)
    ds_sample4.SetGeoTransform([3, 0.1, 0, 48, 0, -0.1])
    ds_sample4.GetRasterBand(1).Fill(255)

  return [sample1_tif, sample2_tif, sample3_tif, sample4_tif]


class GdalMergeTest(unittest.TestCase):

  def setUp(self):
    super().setUp()
    self.binary = os.path.join(
        resources.GetARootDirWithAllResources(),
        'google3/third_party/gdal/gdal_merge',
    )

  def testNoArgs(self):
    # Note that --help and a few other basic commands always report a failure
    # by calling exit(1).  There is no real failure.
    cmd = [self.binary]
    raised = False
    try:
      subprocess.check_output(cmd, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
      raised = True
      self.assertEqual(2, e.returncode)
      self.assertIn('No input files selected.', e.output.decode())
      self.assertIn('Usage: gdal_merge', e.output.decode())
    self.assertTrue(raised)

  def testHelpGeneral(self):
    cmd = [self.binary, '--help-general']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Generic GDAL utility command options:', result)

  def testWithSingleTiff(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      input_path = gcore_util.GetTestFilePath('byte.tif')
      output_tif = os.path.join(tmp_dir, 'test_gdal_merge_1.tif')

      cmd = [self.binary, '-o', output_tif, input_path]
      subprocess.check_call(cmd)

      ds_output = gdal.Open(output_tif)
      self.assertEqual(ds_output.GetRasterBand(1).Checksum(), 4672)

  def testMerge4Tiles(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      output_tif = os.path.join(tmp_dir, 'test_gdal_merge_2.tif')

      cmd = [self.binary, '-q', '-o', output_tif] + create_sample_tiffs(tmp_dir)
      subprocess.check_call(cmd)

      ds_output = gdal.Open(output_tif)
      gt = ds_output.GetGeoTransform()
      expected_gt = [2, 0.1, 0, 49, 0, -0.1]
      self.assertNotEqual(
          ds_output.GetProjectionRef().find('WGS 84'),
          -1,
          'Expected WGS 84\nGot : %s' % (ds_output.GetProjectionRef()),
      )
      for i in range(6):
        self.assertAlmostEqual(
            gt[i],
            expected_gt[i],
            5,
            'Expected : %s\nGot : %s'
            % (
                expected_gt,
                gt,
            ),
        )
      self.assertTrue(
          ds_output.RasterXSize == 20 and ds_output.RasterYSize == 20,
          'Wrong raster dimensions : %d x %d'
          % (ds_output.RasterXSize, ds_output.RasterYSize),
      )
      self.assertEqual(
          ds_output.RasterCount,
          1,
          'Wrong raster count : %d ' % (ds_output.RasterCount),
      )
      self.assertEqual(
          ds_output.GetRasterBand(1).Checksum(), 3508, 'Wrong checksum'
      )

  def testSeparateAndVOptions(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      output_tif = os.path.join(tmp_dir, 'test_gdal_merge_3.tif')

      cmd = [
          self.binary,
          '-separate',
          '-v',
          '-o',
          output_tif,
      ] + create_sample_tiffs(tmp_dir)
      subprocess.check_call(cmd)

      ds_output = gdal.Open(output_tif)
      gt = ds_output.GetGeoTransform()
      expected_gt = [2, 0.1, 0, 49, 0, -0.1]
      self.assertNotEqual(
          ds_output.GetProjectionRef().find('WGS 84'),
          -1,
          'Expected WGS 84\nGot : %s' % (ds_output.GetProjectionRef()),
      )
      for i in range(6):
        self.assertAlmostEqual(
            gt[i],
            expected_gt[i],
            5,
            'Expected : %s\nGot : %s'
            % (
                expected_gt,
                gt,
            ),
        )
      self.assertTrue(
          ds_output.RasterXSize == 20 and ds_output.RasterYSize == 20,
          'Wrong raster dimensions : %d x %d'
          % (ds_output.RasterXSize, ds_output.RasterYSize),
      )
      self.assertEqual(
          ds_output.RasterCount,
          4,
          'Wrong raster count : %d ' % (ds_output.RasterCount),
      )
      self.assertEqual(ds_output.GetRasterBand(1).Checksum(), 0, 'Wrong checksum')

  def testInitOption(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      output_tif = os.path.join(tmp_dir, 'test_gdal_merge_4.tif')

      cmd = [self.binary, '-init', '255', '-o', output_tif] + create_sample_tiffs(
          tmp_dir
      )
      subprocess.check_call(cmd)

      ds_output = gdal.Open(output_tif)
      self.assertEqual(
          ds_output.GetRasterBand(1).Checksum(), 3508, 'Wrong checksum'
      )

  def testMergingWithAlphaBand(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      drv = gdal.GetDriverByName('GTiff')
      srs = osr.SpatialReference()
      srs.SetWellKnownGeogCS('WGS84')
      wkt = srs.ExportToWkt()
      input1_tif = os.path.join(tmp_dir, 'in5.tif')
      with drv.Create(input1_tif, 10, 10, 4) as ds_input1:
        ds_input1.SetProjection(wkt)
        ds_input1.SetGeoTransform([2, 0.1, 0, 49, 0, -0.1])
        ds_input1.GetRasterBand(1).Fill(255)
      input2_tif = os.path.join(tmp_dir, 'in6.tif')
      with drv.Create(input2_tif, 10, 10, 4) as ds_input2:
        ds_input2.SetProjection(wkt)
        ds_input2.SetGeoTransform([2, 0.1, 0, 49, 0, -0.1])
        ds_input2.GetRasterBand(2).Fill(255)
        ds_input2.GetRasterBand(4).Fill(255)
        cs = ds_input2.GetRasterBand(4).Checksum()
      output_tif = os.path.join(tmp_dir, 'test_gdal_merge_5.tif')

      cmd = [self.binary, '-o', output_tif, input1_tif, input2_tif]
      subprocess.check_call(cmd)

      with gdal.Open(output_tif) as ds_output1:
        self.assertEqual(
            ds_output1.GetRasterBand(1).Checksum(), 0, 'Wrong checksum'
        )
        self.assertEqual(
            ds_output1.GetRasterBand(2).Checksum(), cs, 'Wrong checksum'
        )
        self.assertEqual(
            ds_output1.GetRasterBand(3).Checksum(), 0, 'Wrong checksum'
        )
        self.assertEqual(
            ds_output1.GetRasterBand(4).Checksum(), cs, 'Wrong checksum'
        )
      os.unlink(output_tif)

      cmd = [self.binary, '-o', output_tif, input1_tif, input2_tif]
      subprocess.check_call(cmd)

      with gdal.Open(output_tif) as ds_output2:
        self.assertEqual(
            ds_output2.GetRasterBand(1).Checksum(), 0, 'Wrong checksum'
        )
        self.assertEqual(
            ds_output2.GetRasterBand(2).Checksum(), cs, 'Wrong checksum'
        )
        self.assertEqual(
            ds_output2.GetRasterBand(3).Checksum(), 0, 'Wrong checksum'
        )
        self.assertEqual(
            ds_output2.GetRasterBand(4).Checksum(), cs, 'Wrong checksum'
        )


if __name__ == '__main__':
  unittest.main()
