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
"""Tests the gdaladdo (add overlays) commandline application.

See also:
  https://gdal.org/programs/gdaladdo.html
  https://github.com/OSGeo/gdal/blob/master/autotest/utilities/test_gdaladdo.py
  https://github.com/OSGeo/gdal/blob/master/gdal/apps/gdaladdo.cpp
"""

import os
import shutil
import subprocess

from absl import flags
import numpy
from osgeo import gdal

from google3.pyglib import resources
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util

FLAGS = flags.FLAGS


def CreateDataset(filepath: str, driver: gdal.Driver, gdal_type: int, data) -> None:
  """Write a numpy array to a GDAL file.

  Creates a single band raster image using a GDAL driver.  Every effort is
  made to flush the file to the storage.  The shape of the raster is determined
  by the numpy array in data.

  Does no error checking.

  Args:
    filepath: String location to write the file to.  e.g. "/vsimem/junk.tif"
    driver: GDAL driver instance defining the format to write.
      e.g. gdal.GetDriverByName('GTiff')
    gdal_type: GDALDataType of the pixels.  e.g. gdal.GDT_Byte
    data: numpy 2D array of data to put in the raster band.
      e.g. numpy.zeros((2, 4))
  """
  height, width = data.shape
  with driver.Create(filepath, width, height, 1, gdal_type) as dst:
    band = dst.GetRasterBand(1)
    band.WriteArray(data)
    dst.FlushCache()


class GdalAddoTest(gdrivers_util.DriverTestCase):
  NO_PROGRESS = '-q'  # Option to not show the progress bar.
  EXT = '.tif'

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(gdrivers_util.GTIFF_DRIVER, self.EXT)
    self.gdaladdo = os.path.join(resources.GetARootDirWithAllResources(),
                                 'google3/third_party/gdal/gdaladdo')

    # TODO(schwehr): Move this to an apps_util.py.
    self.testdata = os.path.join(
        FLAGS.test_srcdir,
        'google3/third_party/gdal/autotest2/python/apps/testdata',
    )

    gdal.DontUseExceptions()

  def testHelp(self):
    cmd = [self.gdaladdo, '--help']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('cubicspline', result)

  def testNoArgs(self):
    # Note that --help and a few other basic commands always report a failure
    # by calling exit(1).  There is no real failure.
    cmd = [self.gdaladdo]
    with self.assertRaises(subprocess.CalledProcessError) as context:
        subprocess.check_output(cmd, stderr=subprocess.PIPE)
    exception = context.exception
    self.assertEqual(1, exception.returncode)
    error_message = 'gdaladdo --long-usage for full help'
    self.assertIn(error_message, exception.stdout.decode())

  def testOverlay1(self):
    # This copies the full resolution into the overlay.
    filename = 'utm.tif'
    original_filename = os.path.join(self.testdata, filename)
    # gdaladdo modifies an existing file
    with gcore_util.TestTemporaryDirectory(prefix='1') as tmpdir:
      inputpath = os.path.join(tmpdir, filename)
      shutil.copyfile(original_filename, inputpath)

      cmd = [self.gdaladdo, inputpath, '1']
      output = subprocess.check_output(cmd, stderr=subprocess.PIPE).decode()
      message = 'Warning: Overview with subsampling factor of 1 requested.'
      self.assertIn(message, output)

      # Checks some information about the output.
      self.CheckOpen(inputpath)
      checksum = 50235
      self.CheckBand(1, checksum, gdal_type=gdal.GDT_Byte)

      band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(1, band.GetOverviewCount())

      # Bands start with 1 whereas overviews start with 0.
      overview = band.GetOverview(0)
      self.assertEqual(checksum, overview.Checksum())
      size = 512
      self.assertEqual(size, overview.XSize)
      self.assertEqual(size, overview.YSize)

  def testOverlays(self):
    # Create two overviews at half and quarter resolution.
    with gcore_util.TestTemporaryDirectory(prefix='2') as tmpdir:
      filepath = os.path.join(tmpdir, 'sample.tif')
      width = 2000
      height = 1000
      grid = numpy.zeros((height, width))
      grid[slice(200, height), slice(0, 500)] = 1
      grid[slice(200, height), slice(500, width)] = 2
      CreateDataset(filepath, self.driver, gdal.GDT_Byte, grid)

      cmd = [self.gdaladdo, self.NO_PROGRESS, filepath, '2', '4']
      subprocess.check_call(cmd)

      self.CheckOpen(filepath)
      self.CheckBand(1, checksum=47488, gdal_type=gdal.GDT_Byte)
      band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(2, band.GetOverviewCount())

      overview0 = band.GetOverview(0)
      self.assertEqual(44640, overview0.Checksum())
      self.assertEqual(width / 2, overview0.XSize)
      self.assertEqual(height / 2, overview0.YSize)

      overview1 = band.GetOverview(1)
      self.assertEqual(43928, overview1.Checksum())
      self.assertEqual(width / 4, overview1.XSize)
      self.assertEqual(height / 4, overview1.YSize)

  def testOverlaysExternOvrSidecarAndAverage(self):
    # Create two overviews at half and quarter resolution.
    with gcore_util.TestTemporaryDirectory(prefix='2') as tmpdir:
      filepath = os.path.join(tmpdir, 'sample.tif')
      width = 2000
      height = 1000
      grid = numpy.zeros((height, width))
      grid[slice(200, height), slice(0, 500)] = 1
      grid[slice(200, height), slice(500, width)] = 2
      CreateDataset(filepath, self.driver, gdal.GDT_Byte, grid)

      # Open readonly and force a .ovr sidecar.
      cmd = [
          self.gdaladdo, self.NO_PROGRESS, '-ro', '-r', 'average', filepath,
          '4'
      ]
      subprocess.check_call(cmd)

      self.assertTrue(os.path.exists(filepath + '.ovr'))

      self.CheckOpen(filepath)
      self.CheckBand(1, checksum=47488, gdal_type=gdal.GDT_Byte)
      band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(1, band.GetOverviewCount())

      overview = band.GetOverview(0)
      self.assertEqual(43928, overview.Checksum())
      self.assertEqual(width / 4, overview.XSize)
      self.assertEqual(height / 4, overview.YSize)

  def testClean(self):
    # Create two overviews at half and quarter resolution.
    with gcore_util.TestTemporaryDirectory(prefix='clean') as tmpdir:
      filepath = os.path.join(tmpdir, 'sample.tif')
      width = 2000
      height = 1000
      grid = numpy.zeros((height, width))
      CreateDataset(filepath, self.driver, gdal.GDT_Byte, grid)

      cmd = [self.gdaladdo, self.NO_PROGRESS, filepath, '16']
      subprocess.check_call(cmd)

      self.CheckOpen(filepath)
      band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(1, band.GetOverviewCount())

      # Remove the overlay
      cmd = [self.gdaladdo, self.NO_PROGRESS, '-clean', filepath]
      subprocess.check_call(cmd)

      self.CheckOpen(filepath)
      band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(0, band.GetOverviewCount())

  def testCleanWithSidecar(self):
    # Create two overviews at half and quarter resolution.
    with gcore_util.TestTemporaryDirectory(prefix='clean') as tmpdir:
      filepath = os.path.join(tmpdir, 'sample.tif')
      width = 2000
      height = 1000
      grid = numpy.zeros((height, width))
      CreateDataset(filepath, self.driver, gdal.GDT_Byte, grid)

      cmd = [self.gdaladdo, self.NO_PROGRESS, '-ro', filepath, '16']
      subprocess.check_call(cmd)

      # Make sure the sidecar got created.
      self.assertTrue(os.path.exists(filepath + '.ovr'))

      self.CheckOpen(filepath)
      band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(1, band.GetOverviewCount())

      # Remove the overlay
      cmd = [self.gdaladdo, self.NO_PROGRESS, '-clean', filepath]
      subprocess.check_call(cmd)

      # The sidecar is gone.
      self.assertFalse(os.path.exists(filepath + '.ovr'))


if __name__ == '__main__':
  googletest.main()
