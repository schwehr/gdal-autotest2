# Copyright 2025 Google Inc. All Rights Reserved.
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
# This is a rewrite of a file licensed as follows:
#
# SPDX-License-Identifier: MIT
"""Test the WEBP raster driver in GDAL.

Format is described here:

https://gdal.org/drivers/raster/webp.html

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/webp.py
"""

import glob
import os

from osgeo import gdal

from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util

DRIVER = gdrivers_util.WEBP_DRIVER
EXT = '.webp'


class WebpTest(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)

  def getTestFilePath(self, filename):
    return gdrivers_util.GetTestFilePath(os.path.join(DRIVER, filename))

  def testInfo(self):
    with gdal.quiet_errors():
      globpath = gdrivers_util.GetTestFilePath(DRIVER) + '/*.json'
      for jsonfile in sorted(glob.glob(globpath)):
        filepath = os.path.splitext(jsonfile)[0]
        with self.subTest(input=os.path.basename(filepath)):
          self.CheckOpen(filepath)
          self.CheckInfo()

  # Skip test_webp_2 - info test with rgbsmall.webp.

  def test_webp_3(self):
    src_ds = gdal.Open(gdrivers_util.GetTestFilePath('gtiff/rgbsmall.tif'))
    filename = '/vsimem/test_webp_3.webp'
    with self.driver.CreateCopy(filename, src_ds, options=['QUALITY=80']) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 21787)

    self.driver.Delete(filename)

  def test_webp_4(self):
    src_filename = gdrivers_util.GetTestFilePath('gtiff/stefan_full_rgba.tif')
    src_ds = gdal.Open(src_filename)

    filename = '/vsimem/test_webp_4.webp'
    with self.driver.CreateCopy(filename, src_ds) as ds:
      self.assertEqual(
          ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
          'LOSSY',
      )
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 29229)
      self.assertEqual(ds.GetRasterBand(4).Checksum(), 10807)

    self.driver.Delete(filename)

  def test_webp_5(self):
    self.assertIn(
        'LOSSLESS', self.driver.GetMetadata()['DMD_CREATIONOPTIONLIST']
    )

    src_filename = gdrivers_util.GetTestFilePath('gtiff/stefan_full_rgba.tif')
    src_ds = gdal.Open(src_filename)

    filename = '/vsimem/test_webp_5.webp'
    options = ['LOSSLESS=YES']
    with self.driver.CreateCopy(filename, src_ds, options=options) as ds:
      self.assertEqual(
          ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
          'LOSSLESS',
      )

      self.assertEqual(ds.GetRasterBand(1).Checksum(), 18536)
      self.assertEqual(ds.GetRasterBand(4).Checksum(), 10807)

    self.driver.Delete(filename)

  def test_webp_6(self):
    self.assertIn('EXACT', self.driver.GetMetadata()['DMD_CREATIONOPTIONLIST'])

    src_filename = gdrivers_util.GetTestFilePath('gtiff/stefan_full_rgba.tif')
    src_ds = gdal.Open(src_filename)

    filename = '/vsimem/test_webp_6.webp'
    options = ['LOSSLESS=YES', 'EXACT=1']
    with self.driver.CreateCopy(filename, src_ds, options=options) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 12603)
      self.assertEqual(ds.GetRasterBand(4).Checksum(), 10807)

    self.driver.Delete(filename)

  def test_webp_lossless_copy(self):
    src_ds = gdal.Open(self.getTestFilePath('rgbsmall.webp'))

    filename = '/vsimem/test_webp_lossless_copy.webp'
    self.assertIsNotNone(self.driver.CreateCopy(filename, src_ds))

    data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
    with open(src_ds.GetDescription(), 'rb') as f:
      expect = f.read()
      self.assertEqual(data, expect)

    self.driver.Delete(filename)

  def test_webp_lossless_copy_with_xmp(self):
    src_ds = gdal.Open(self.getTestFilePath('rgbsmall_with_xmp.webp'))

    filename = '/vsimem/test_webp_lossless_copy_with_xmp.webp'
    options = ['LOSSLESS_COPY=YES']
    self.assertIsNotNone(
        self.driver.CreateCopy(filename, src_ds, options=options)
    )

    data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
    with open(src_ds.GetDescription(), 'rb') as f:
      expect = f.read()
      self.assertEqual(data, expect)

    self.driver.Delete(filename)


if __name__ == '__main__':
  googletest.main()
