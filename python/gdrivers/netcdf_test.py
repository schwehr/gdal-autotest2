# Copyright 2014 Google Inc. All Rights Reserved.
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

# This is a complete rewrite of a file licensed as follows:

# Copyright (c) 2007, Frank Warmerdam <warmerdam@pobox.com>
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

"""Test NetCDF reading.

Format is described here:

https://gdal.org/drivers/raster/netcdf.html

Inspired by autotest/gdrivers/netcdf*.py:

https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/netcdf.py
https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/netcdf_cf.py
https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/netcdf_cfchecks.py
https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/netcdf_multidim.py
"""

import glob
import json
import multiprocessing
import os
import shutil
import struct
import subprocess
import sys
import unittest

from absl import flags
import numpy
from osgeo import gdal
from osgeo import ogr
from osgeo import osr
import psutil

from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util

FLAGS = flags.FLAGS
DRIVER = 'netcdf'
EXT = '.nc'


def _ncdump_path() -> str:
  return os.path.join(FLAGS.test_srcdir, 'google3/third_party/netcdf/ncdump')


def netcdf_have_ncdump() -> bool:
  """Returns true if ncdump is available."""
  return os.path.exists(_ncdump_path())


def netcdf_ncdump(filename: str) -> str:
  """Runs ncdump on the given file and returns the output."""
  return subprocess.check_output([_ncdump_path(), filename]).decode('utf-8')


class NetcdfTest(gdrivers_util.DriverTestCase, parameterized.TestCase):
  """NetCDF Classic format."""

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)
    gdal.DontUseExceptions()

  def getTestFilePath(self, filename: str):
    return gdrivers_util.GetTestFilePath(os.path.join(DRIVER, filename))

  def netcdf_check_vars(
      self,
      filename: str,
      vals_global: dict[str, str] | None = None,
      vals_band: dict[str, str] | None = None,
  ):
    """Check metadata and values for a NetCDF file."""
    filepath = self.getTestFilePath(filename)
    with gdal.Open(filepath) as src_ds:
      self.assertIsNotNone(src_ds)

      metadata_global = src_ds.GetMetadata()
      self.assertIsNotNone(metadata_global)

      missval = src_ds.GetRasterBand(1).GetNoDataValue()
      self.assertEqual(missval, 1)

      metadata_band = src_ds.GetRasterBand(1).GetMetadata()
      self.assertIsNotNone(metadata_band)

      metadata = metadata_global
      vals = vals_global
      if vals is None:
        vals = dict()
      for k, v in vals.items():
        self.assertIn(k, metadata)
        # strip { and } as new driver uses these for array values
        mk = metadata[k].lstrip('{ ').rstrip('} ')
        self.assertEqual(mk, v)

      metadata = metadata_band
      vals = vals_band
      if vals is None:
        vals = dict()
      for k, v in vals.items():
        self.assertIn(k, metadata)
        # strip { and } as new driver uses these for array values
        mk = metadata[k].lstrip('{ ').rstrip('} ')
        self.assertEqual(mk, v)

  def netcdf_test_copy(
      self, ifile, band, checksum, opts=None, check_stats=True
  ):
    """Test file copy."""
    opts = [] if opts is None else opts
    self.CheckOpen(f'{ifile}', check_driver=False)
    if checksum is not None:
      self.CheckBand(band, checksum)
    self.CheckCreateCopy(options=opts, check_stats=check_stats)

  def netcdf_test_copy_timeout(
      self,
      ifile,
      band,
      checksum,
      opts=None,
      timeout=None,
  ):
    """Test file copy with optional timeout."""
    if timeout is None:
      self.netcdf_test_copy(ifile, band, checksum, opts)
    else:
      sys.stdout.write('.')
      sys.stdout.flush()

      proc = multiprocessing.Process(
          target=self.netcdf_test_copy,
          args=(ifile, band, checksum, opts),
      )
      proc.start()
      proc.join(timeout)

      # If proc is alive after timeout we must terminate it, and return fail
      # valgrind detects memory leaks when this occurs (although it should never
      # happen).
      if proc.is_alive():
        proc.terminate()
        self.fail(
            f'testCreateCopy() has reached timeout limit of {timeout} seconds'
        )

  # Check support for DEFLATE compression, requires HDF5 and zlib.
  def netcdf_test_deflate(
      self,
      ifile: str,
      checksum: int,
      zlevel: int = 1,
      timeout: int | None = None,
  ):
    """Test DEFLATE compression."""
    ofile1_opts = ['FORMAT=NC4C', 'COMPRESS=NONE']
    ofile2_opts = ['FORMAT=NC4C', 'COMPRESS=DEFLATE', f'ZLEVEL={str(zlevel)}']

    self.assertTrue(os.path.exists(ifile))

    self.netcdf_test_copy_timeout(ifile, 1, checksum, ofile1_opts, timeout)
    ofile1 = self.dst_file

    self.netcdf_test_copy_timeout(ifile, 1, checksum, ofile2_opts, timeout)
    ofile2 = self.dst_file

    # Make sure compressed file is smaller than uncompressed files.
    size1 = os.path.getsize(ofile1)  # pyrefly: ignore[bad-argument-type]
    size2 = os.path.getsize(ofile2)  # pyrefly: ignore[bad-argument-type]

    self.assertLess(size2, size1)

  def test_netcdf_pamless(self):
    # NetCDF-4 format was loading with hdf5image driver before NETCDF_HAS_NC4.
    self.CheckOpen(self.getTestFilePath('trmm-nc4.nc'), check_driver=True)
    self.CheckProjection('')
    self.CheckGeoTransform((-80.0, 0.25, 0.0, -10.0, 0.0, -0.25))
    self.assertEqual(1, self.src.RasterCount)  # pyrefly: ignore[missing-attribute]
    band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
    self.assertEqual(14, band.Checksum())
    self.assertEqual('-9999.9004', band.GetMetadata_Dict()['_FillValue'])

  def test_driver_environment(self):
    # Get capabilities from driver.
    metadata = self.driver.GetMetadata()
    self.assertIsNotNone(metadata)
    self.assertEqual('YES', metadata['NETCDF_HAS_NC2'])
    self.assertEqual(metadata['NETCDF_HAS_NC4'], 'YES')
    self.assertEqual('YES', metadata['NETCDF_HAS_NETCDF_MEM'])

    # e.g., '4.6.1 of redacted redacted $'
    self.assertIn('4.', metadata['NETCDF_VERSION'])

    self.assertEqual('CF-1.5', metadata['NETCDF_CONVENTIONS'])

    self.assertNotIn('NETCDF_HAS_HDF4', metadata)

    # Used only for debugging.
    self.assertNotIn('ENABLE_NCDUMP', metadata)

  def test_netcdf_projection(self):
    self.CheckOpen(self.getTestFilePath('orog_CRCM1.nc'))
    self.CheckProjection(
        'PROJCS["unnamed",'
        '    GEOGCS["WGS 84",'
        '        DATUM["WGS_1984",'
        '            SPHEROID["WGS 84",6378137,298.257223563,'
        '                AUTHORITY["EPSG","7030"]],'
        '            TOWGS84[0,0,0,0,0,0,0],'
        '                AUTHORITY["EPSG","6326"]],'
        '        PRIMEM["Greenwich",0,'
        '            AUTHORITY["EPSG","8901"]],'
        '        UNIT["degree",0.0174532925199433,'
        '            AUTHORITY["EPSG","9108"]],'
        '        AUTHORITY["EPSG","4326"]],'
        '    PROJECTION["Polar_Stereographic"],'
        '    PARAMETER["latitude_of_origin",60],'
        '    PARAMETER["central_meridian",263],'
        '    PARAMETER["scale_factor",1],'
        '    PARAMETER["false_easting",3450000],'
        '    PARAMETER["false_northing",7450000],'
        '    UNIT["metre",1,'
        '        AUTHORITY["EPSG","9001"]]]'
    )

  def testGoesFdcf(self):
    # GOES geosyncronous satellite fire detection asset.
    filename = 'OR_ABI-L2-FDCF-M6_G17_s20192011300341_e20192011309408_c20192011309501.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(filepath)

    self.CheckShape(512, 512, 0)

    self.assertEqual(self.src.GetMetadataDomainList(), ['', 'SUBDATASETS'])  # pyrefly: ignore[missing-attribute]
    subdatasets = self.src.GetMetadata('SUBDATASETS')  # pyrefly: ignore[missing-attribute]
    # Drop the _DESC
    subdatasets = {k: v for (k, v) in subdatasets.items() if 'DESC' not in k}
    names = [v.split(':')[-1] for v in subdatasets.values()]
    # The HDF5 driver prepended each field name with "//".
    # The order also changed from ['Area', 'DQF', 'Mask', 'Power', 'Temp'].
    expected = ['Area', 'Temp', 'Mask', 'Power', 'DQF']
    self.assertEqual(expected, names)
    metadata = self.src.GetMetadata()  # pyrefly: ignore[missing-attribute]
    self.assertLen(metadata, 29)  # Was 384 with the HDF5 driver.
    self.assertEqual('CF-1.7', metadata['NC_GLOBAL#Conventions'])
    self.assertEqual('FM2', metadata['NC_GLOBAL#instrument_ID'])
    self.assertEqual('G17', metadata['NC_GLOBAL#platform_ID'])

  def test_goes_fdcf_dqf(self):
    # GOES geosyncronous satellite fire detection asset.
    filename = (
        'OR_ABI-L2-FDCF-M6_G17_s20192011300341_e20192011309408_c20192011309501'
        '.nc'
    )
    filepath = f'NETCDF:{self.getTestFilePath(filename)}:DQF'
    with gdal.quiet_errors():
      self.CheckOpen(filepath, False)  # Opens with the hdf5image driver.

    self.CheckShape(5424, 5424, 1)
    self.CheckGeoTransform((
        -5434894.700982174,
        2004.017315487541,
        0.0,
        -5434895.218222249,
        0.0,
        2004.017315487541,
    ))
    wkt = (
        'PROJCS["unnamed",'
        'GEOGCS["unknown",'
        '    DATUM["unnamed",'
        '        SPHEROID["Spheroid",6378137,298.2572221]],'
        '    PRIMEM["Greenwich",0],'
        '    UNIT["degree",0.0174532925199433,'
        '        AUTHORITY["EPSG","9122"]]],'
        'PROJECTION["Geostationary_Satellite"],'
        'PARAMETER["central_meridian",-137],'
        'PARAMETER["satellite_height",35786023],'
        'PARAMETER["false_easting",0],'
        'PARAMETER["false_northing",0],'
        'UNIT["metre",1,AUTHORITY["EPSG","9001"]],'
        'EXTENSION["PROJ4","+proj=geos +lon_0=-137 +h=35786023 +x_0=0 +y_0=0 '
        '+ellps=GRS80 +units=m +no_defs +sweep=x"]]'
    )

    self.CheckProjection(wkt)
    self.CheckBand(1, 46173, gdal.GDT_Int8, None, 0, 5.0)
    metadata = self.src.GetMetadata()  # pyrefly: ignore[missing-attribute]
    self.assertLen(metadata, 68)
    self.assertEqual('CF-1.7', metadata['NC_GLOBAL#Conventions'])

    band = self.src.GetRasterBand(1)  # pyrefly: ignore[missing-attribute]
    metadata = band.GetMetadata_Dict()
    self.assertLen(metadata, 24)
    self.assertEqual('6', metadata['number_of_qf_values'])
    self.assertEqual('true', metadata['_Unsigned'])

  def test_honor_valid_range(self):
    # Area has an invalid valid_range of 0:-6
    filename = 'OR_ABI-L2-FDCF-M6_G17_s20192011300341_e20192011309408_c20192011309501.nc'
    filepath = f'NETCDF:{self.getTestFilePath(filename)}:Area'

    expected_stats = [0.0, 8896.0, 53.08108108108107, 625.4866665265016]

    expect = (
        'Unhandled X/Y axis unit rad. SRS will ignore axis unit and be likely'
        ' wrong.'
    )
    with gdal.quiet_errors():
      src = gdal.OpenEx(filepath)
      band = src.GetRasterBand(1)
      stats = band.GetStatistics(False, True)
      self.assertIterAlmostEqual(expected_stats, stats)
      msg = gdal.GetLastErrorMsg()
      self.assertIn(expect, msg)
      src = None  # pylint: disable=unused-variable

    with gdal.quiet_errors():
      src = gdal.OpenEx(filepath, open_options=['HONOUR_VALID_RANGE=FALSE'])
      band = src.GetRasterBand(1)
      msg = gdal.GetLastErrorMsg()
      self.assertIn(expect, msg)
      gdal.ErrorReset()
      stats = band.GetStatistics(False, True)
      self.assertIterAlmostEqual(expected_stats, stats)
      msg = gdal.GetLastErrorMsg()
      self.assertEmpty(msg)
      src = None  # pylint: disable=unused-variable

    with gdal.quiet_errors():
      src = gdal.OpenEx(filepath, open_options=['HONOUR_VALID_RANGE=TRUE'])
      band = src.GetRasterBand(1)
      stats = band.GetStatistics(False, True)
      self.assertIterAlmostEqual(expected_stats, stats)
      msg = gdal.GetLastErrorMsg()
      self.assertIn(expect, msg)
      src = None  # pylint: disable=unused-variable

  def test_info(self):
    globpath = f'{gdrivers_util.GetTestFilePath(DRIVER)}/*.json'
    for jsonfile in sorted(glob.glob(globpath)):
      filepath = os.path.splitext(jsonfile)[0]
      with self.subTest(input=os.path.basename(filepath)):
        with gdal.quiet_errors():
          self.CheckOpen(filepath)
          self.CheckInfo()

  def test_netcdf_1_bug636(self):
    # Perform simple read test for NetCDF files not created with GMT.
    # https://trac.osgeo.org/gdal/ticket/636
    filepath = self.getTestFilePath('bug636.nc')
    with gdal.quiet_errors():
      self.CheckOpen(f'NETCDF:{filepath}:tas')
    self.CheckGeoTransform((-1.406, 2.812, 0, 89.257, 0, -2.789))
    self.CheckBand(1, 31621, gdal.GDT_Float32, 1e20)

  def test_netcdf_2_createcopy(self):
    filepath = gdrivers_util.GetTestFilePath('gtiff/byte.tif')
    self.CheckOpen(filepath, gdrivers_util.GTIFF_DRIVER)
    self.CheckCreateCopy()
    del self.dst

    # Test update mode
    ds = gdal.Open(self.dst_file, gdal.GA_Update)
    self.assertIsNotNone(ds)
    self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())

  # test_netcdf_3 done as a CheckInfo with sombrero.grd.

  def test_netcdf_4(self):
    filename = 'foo_5dimensional.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(f'NETCDF:{filepath}:temperature')
    self.assertIsNotNone(self.src)
    self.CheckBand(3, 1108)

  def test_netcdf_5(self):
    filename = 'foo_5dimensional.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(f'NETCDF:{filepath}:temperature')
    self.assertIsNotNone(self.src)
    self.CheckBand(7, 1149)

  def test_netcdf_6(self):
    filename = 'cf_lcc1sp.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(f'{filepath}')
    self.assertIsNotNone(self.src)
    prj = self.src.GetProjection()

    sr = osr.SpatialReference()
    sr.ImportFromWkt(prj)
    lat_origin = sr.GetProjParm('latitude_of_origin')

    self.assertEqual(lat_origin, 25)

  def test_netcdf_7(self):
    filename = 'cf_lcc2sp.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(f'{filepath}')
    self.assertIsNotNone(self.src)
    prj = self.src.GetProjection()

    sr = osr.SpatialReference()
    sr.ImportFromWkt(prj)
    std_p1 = sr.GetProjParm('standard_parallel_1')
    std_p2 = sr.GetProjParm('standard_parallel_2')

    self.assertEqual(std_p1, 33.0)
    self.assertEqual(std_p2, 45.0)

  def test_netcdf_8(self):
    filename = 'cf_aea2sp_invf.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(f'{filepath}')
    self.assertIsNotNone(self.src)

    srs = osr.SpatialReference()
    srs.ImportFromWkt(self.src.GetProjection())

    proj = srs.GetAttrValue('PROJECTION')
    self.assertEqual(proj, 'Albers_Conic_Equal_Area')

    param = srs.GetProjParm('latitude_of_center')
    self.assertEqual(param, 37.5)

    param = srs.GetProjParm('longitude_of_center')
    self.assertEqual(param, -96)

  def test_netcdf_9(self):
    filepath = self.getTestFilePath('cf_no_sphere.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    prj = ds.GetProjection()

    sr = osr.SpatialReference()
    sr.ImportFromWkt(prj)
    spheroid = sr.GetAttrValue('SPHEROID')

    self.assertEqual(spheroid, 'WGS 84')

  # Check if km pixel size makes it through to gt.
  def test_netcdf_10(self):
    filepath = self.getTestFilePath('cf_no_sphere.nc')
    ds = gdal.OpenEx(filepath, open_options=['PRESERVE_AXIS_UNIT_IN_CRS=YES'])
    self.assertIsNotNone(ds)

    prj = ds.GetProjection()
    gt = ds.GetGeoTransform()

    gt1 = (
        -1897186.0290038721,
        5079.3608398440065,
        0.0,
        2674684.0244560046,
        0.0,
        -5079.4721679684635,
    )
    gt2 = (
        -1897.186029003872,
        5.079360839844003,
        0.0,
        2674.6840244560044,
        0.0,
        -5.079472167968456,
    )

    if gt != gt1:
      sr = osr.SpatialReference()
      sr.ImportFromWkt(prj)
      # New driver uses UNIT vattribute instead of scaling values.
      self.assertEqual(sr.GetAttrValue('PROJCS|UNIT', 1), '1000')
      self.assertEqual(gt, gt2)

  # Check if ll gets caught in km pixel size check.
  def test_netcdf_11(self):
    filepath = self.getTestFilePath('cf_geog.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()

    self.assertEqual(gt, (-0.5, 1.0, 0.0, 10.5, 0.0, -1.0))

  # Check that we get a geotransform from a file with a long/lat grid mapping.
  def test_netcdf_cf_geog_with_srs(self):
    filepath = self.getTestFilePath('cf_geog_with_srs.nc')
    gdal.ErrorReset()
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    self.assertEqual(gdal.GetLastErrorMsg(), '')

    gt = ds.GetGeoTransform()
    self.assertIterAlmostEqual(gt, [-0.1, 0.2, 0, -79.1, 0, -0.2], delta=1e-2)

    self.assertIsNotNone(ds.GetSpatialRef())

  # Check that we get a geotransform from a file with variable indexed by
  # lon, lat and lon, lat indicated as values of coordinates attribute.
  def test_netcdf_cf_lon_lat_with_coordinates_no_crs(self):
    filepath = self.getTestFilePath('cf_lon_lat_with_coordinates_no_crs.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()
    self.assertIterAlmostEqual(
        gt, [-0.5, 1.0, 0.0, 42.5, 0.0, -1.0], delta=1e-2
    )

  # Check that we get a geotransform from a file with variable indexed by
  # variables called latitude, longitude but without CF conventions.
  def test_netcdf_longitude_latitude(self):
    filepath = self.getTestFilePath('longitude_latitude.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()
    self.assertIterAlmostEqual(
        gt,
        [
            -180.0416,
            0.0833,
            0.0,
            -79.7916,
            0.0,
            -0.0833,
        ],
        delta=1e-4,
    )

  # Check for scale/offset set/get.
  def test_netcdf_12(self):
    filepath = self.getTestFilePath('scale_offset.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    self.assertEqual(ds.GetRasterBand(1).GetScale(), 0.01)
    self.assertEqual(ds.GetRasterBand(1).GetOffset(), 1.5)

    out_filename = self.create_tempfile('out.nc').full_path

    self.driver.CreateCopy(out_filename, ds)

    ds = gdal.Open(out_filename)
    self.assertIsNotNone(ds)

    scale = ds.GetRasterBand(1).GetScale()
    offset = ds.GetRasterBand(1).GetOffset()

    self.assertEqual(scale, 0.01)
    self.assertEqual(offset, 1.5)

  # Check for scale/offset = None if no scale or offset is available.
  def test_netcdf_13(self):
    filepath = self.getTestFilePath('no_scale_offset.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    scale = ds.GetRasterBand(1).GetScale()
    offset = ds.GetRasterBand(1).GetOffset()

    self.assertIsNone(scale)
    self.assertIsNone(offset)

  # Check for scale/offset for two variables.
  def test_netcdf_two_vars_as_subdatasets(self):
    filepath = self.getTestFilePath('two_vars_scale_offset.nc')
    ds = gdal.Open(f'NETCDF:{filepath}:z')
    self.assertIsNotNone(ds)

    scale = ds.GetRasterBand(1).GetScale()
    offset = ds.GetRasterBand(1).GetOffset()

    self.assertEqual(scale, 0.01)
    self.assertEqual(offset, 1.5)

    ds = gdal.Open(f'NETCDF:{filepath}:q')
    self.assertIsNotNone(ds)

    scale = ds.GetRasterBand(1).GetScale()
    offset = ds.GetRasterBand(1).GetOffset()

    self.assertEqual(scale, 0.1)
    self.assertEqual(offset, 2.5)

  # Check for opening similar variables as multiple bands of the same dataset.
  def test_netcdf_two_vars_as_multiple_bands(self):
    filepath = self.getTestFilePath('two_vars_scale_offset.nc')
    ds = gdal.OpenEx(filepath, open_options=['VARIABLES_AS_BANDS=YES'])
    self.assertIsNotNone(ds)
    self.assertEqual(ds.RasterCount, 2)

    scale = ds.GetRasterBand(1).GetScale()
    offset = ds.GetRasterBand(1).GetOffset()

    self.assertEqual(scale, 0.01)
    self.assertEqual(offset, 1.5)

    scale = ds.GetRasterBand(2).GetScale()
    offset = ds.GetRasterBand(2).GetOffset()

    self.assertEqual(scale, 0.1)
    self.assertEqual(offset, 2.5)

  # Check support for netcdf-2 (64 bit).
  def test_netcdf_15(self):
    # This assumes that NetCDF has NC2 support.
    filepath = self.getTestFilePath('trmm-nc2.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

  # Check support for netcdf-4.
  def test_netcdf_16(self):
    filepath = self.getTestFilePath('trmm-nc4.nc')

    # test with Open()
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds, 'GDAL did not open file')
    name = ds.GetDriver().GetDescription()
    self.assertEqual(name.lower(), self.driver_name)

    # test with Identify()
    driver = gdal.IdentifyDriver(filepath)
    self.assertIsNotNone(driver)
    name = driver.GetDescription()
    self.assertEqual(name.lower(), self.driver_name)

  # Check support for netcdf-4 - make sure HDF5 is not read by netcdf driver.
  def test_netcdf_17(self):
    filepath = gdrivers_util.GetTestFilePath('hdf5/groups.h5')

    # test with Open()
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    name = ds.GetDriver().GetDescription()
    self.assertNotEqual(name.lower(), self.driver_name)

    # test with Identify()
    driver = gdal.IdentifyDriver(filepath)
    self.assertIsNotNone(driver)
    name = driver.GetDescription()
    self.assertNotEqual(name.lower(), self.driver_name)

  # Check support for netcdf-4 classic (NC4C).
  def test_netcdf_18(self):
    filepath = self.getTestFilePath('trmm-nc4c.nc')

    # test with Open()
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    name = ds.GetDriver().GetDescription()
    self.assertEqual(name.lower(), self.driver_name)

    # test with Identify()
    driver = gdal.IdentifyDriver(filepath)
    self.assertIsNotNone(driver)
    name = driver.GetDescription()
    self.assertEqual(name.lower(), self.driver_name)

  # Check support for reading with DEFLATE compression.
  def test_netcdf_19(self):
    filepath = self.getTestFilePath('trmm-nc4z.nc')
    self.CheckOpen(filepath, check_driver=True)
    self.CheckBand(1, 14)

  def test_netcdf_20(self):
    filepath = gdrivers_util.GetTestFilePath('gtiff/utm.tif')
    self.CheckOpen(filepath, check_driver=gdrivers_util.GTIFF_DRIVER)
    return self.netcdf_test_deflate(filepath, 50235)

  # TODO: b/430052067 - test_netcdf_21 - test requires gdalwarp / creating tif
  # Check support for hdf4.
  def test_netcdf_22(self):
    metadata = self.driver.GetMetadata()
    self.assertIsNone(metadata.get('NETCDF_HAS_HDF4'))

  # Check support for hdf4 - make sure hdf4 file is not read by netcdf driver.
  def test_netcdf_23(self):
    filepath = gdrivers_util.GetTestFilePath('hdf4/hdifftst2.hdf')

    # test with Open()
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    name = ds.GetDriver().GetDescription()
    self.assertNotEqual(name, self.driver_name)
    name = gdal.IdentifyDriver(filepath).GetDescription()
    self.assertNotEqual(name, self.driver_name)

  # Check support for reading single values and array values attributes.
  def test_netcdf_24(self):
    vals_global = {
        'NC_GLOBAL#test': 'testval',
        'NC_GLOBAL#valid_range_i': '0,255',
        'NC_GLOBAL#valid_min': '10.1',
        'NC_GLOBAL#test_b': '1',
    }
    vals_band = {
        '_Unsigned': 'true',
        'valid_min': '10.1',
        'valid_range_b': '1,10',
        'valid_range_d': '0.1111112222222,255.555555555556',
        'valid_range_f': '0.1111111,255.5556',
        'valid_range_s': '0,255',
    }

    self.netcdf_check_vars('nc_vars.nc', vals_global, vals_band)

  # Check support for NC4 reading single values and array values attributes.
  def test_netcdf_24_nc4(self):
    vals_global = {
        'NC_GLOBAL#test': 'testval',
        'NC_GLOBAL#test_string': 'testval_string',
        'NC_GLOBAL#valid_range_i': '0,255',
        'NC_GLOBAL#valid_min': '10.1',
        'NC_GLOBAL#test_b': '-100',
        'NC_GLOBAL#test_ub': '200',
        'NC_GLOBAL#test_s': '-16000',
        'NC_GLOBAL#test_us': '32000',
        'NC_GLOBAL#test_l': '-2000000000',
        'NC_GLOBAL#test_ul': '4000000000',
    }
    vals_band = {
        'test_string_arr': 'test,string,arr',
        'valid_min': '10.1',
        'valid_range_b': '1,10',
        'valid_range_ub': '1,200',
        'valid_range_s': '0,255',
        'valid_range_us': '0,32000',
        'valid_range_l': '0,255',
        'valid_range_ul': '0,4000000000',
        'valid_range_d': '0.1111112222222,255.555555555556',
        'valid_range_f': '0.1111111,255.5556',
    }

    self.netcdf_check_vars('nc4_vars.nc', vals_global, vals_band)

  # Check support for writing single values and array values attributes.
  def test_netcdf_25(self):
    ifile = self.getTestFilePath('nc_vars.nc')
    self.netcdf_test_copy(ifile, 1, None)
    out_filename = self.dst_file

    vals_global = {
        'NC_GLOBAL#test': 'testval',
        'NC_GLOBAL#valid_range_i': '0,255',
        'NC_GLOBAL#valid_min': '10.1',
        'NC_GLOBAL#test_b': '1',
    }
    vals_band = {
        '_Unsigned': 'true',
        'valid_min': '10.1',
        'valid_range_b': '1,10',
        'valid_range_d': '0.1111112222222,255.555555555556',
        'valid_range_f': '0.1111111,255.5556',
        'valid_range_s': '0,255',
    }

    self.netcdf_check_vars(out_filename, vals_global, vals_band)  # pyrefly: ignore[bad-argument-type]

  # Check support for NC4 writing single values and array values attributes.
  def test_netcdf_25_nc4(self):
    ifile = self.getTestFilePath('nc4_vars.nc')
    self.netcdf_test_copy(ifile, 1, None, opts=['FORMAT=NC4'])
    out_filename = self.dst_file

    vals_global = {
        'NC_GLOBAL#test': 'testval',
        'NC_GLOBAL#test_string': 'testval_string',
        'NC_GLOBAL#valid_range_i': '0,255',
        'NC_GLOBAL#valid_min': '10.1',
        'NC_GLOBAL#test_b': '-100',
        'NC_GLOBAL#test_ub': '200',
        'NC_GLOBAL#test_s': '-16000',
        'NC_GLOBAL#test_us': '32000',
        'NC_GLOBAL#test_l': '-2000000000',
        'NC_GLOBAL#test_ul': '4000000000',
    }
    vals_band = {
        'test_string_arr': 'test,string,arr',
        'valid_min': '10.1',
        'valid_range_b': '1,10',
        'valid_range_ub': '1,200',
        'valid_range_us': '0,32000',
        'valid_range_l': '0,255',
        'valid_range_ul': '0,4000000000',
        'valid_range_d': '0.1111112222222,255.555555555556',
        'valid_range_f': '0.1111111,255.5556',
        'valid_range_s': '0,255',
    }

    self.netcdf_check_vars(out_filename, vals_global, vals_band)  # pyrefly: ignore[bad-argument-type]

  # Check reading a file with valid_range with float values.
  def test_netcdf_float_valid_range(self):
    filepath = self.getTestFilePath('float_valid_range.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    minmax = ds.GetRasterBand(1).ComputeRasterMinMax()
    self.assertAlmostEqual(minmax[0], 0.1, delta=1e-2)
    self.assertAlmostEqual(minmax[1], 0.9, delta=1e-2)

  # Check reading a file with valid_min and valid_max with float values.
  def test_netcdf_float_valid_min_max(self):
    filepath = self.getTestFilePath('float_valid_min_max.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    minmax = ds.GetRasterBand(1).ComputeRasterMinMax()
    self.assertAlmostEqual(minmax[0], 0.1, delta=1e-2)
    self.assertAlmostEqual(minmax[1], 0.9, delta=1e-2)

  # Check support for WRITE_BOTTOMUP file creation option.
  # Use a dummy file with no lon/lat info to force a different checksum
  # depending on y-axis order.
  def test_netcdf_26(self):
    filepath = self.getTestFilePath('int16-nogeo.nc')

    # test default config
    self.CheckOpen(filepath)
    self.CheckBand(1, 4672)
    with gdal.quiet_errors():
      self.CheckCreateCopy()

    # test WRITE_BOTTOMUP=NO
    self.CheckOpen(filepath)
    self.CheckCreateCopy(
        options=['WRITE_BOTTOMUP=NO'],
        checksums=[4855],
    )

  # Check support for GDAL_NETCDF_BOTTOMUP configuration option.
  def test_netcdf_27(self):
    filepath = self.getTestFilePath('int16-nogeo.nc')

    # test default config
    with gdal.config_option('GDAL_NETCDF_BOTTOMUP', None):
      self.CheckOpen(filepath)
      self.CheckBand(1, 4672)

    # test GDAL_NETCDF_BOTTOMUP=NO
    with gdal.config_option('GDAL_NETCDF_BOTTOMUP', 'NO'):
      self.CheckOpen(filepath)
      self.CheckBand(1, 4855)

  # Check support for GDAL_NETCDF_ASSUME_LONGLAT configuration option.
  def test_netcdf_assume_longlat(self):
    filepath = self.getTestFilePath('trmm-nc2.nc')

    # test default config
    with gdal.config_option('GDAL_NETCDF_ASSUME_LONGLAT', 'YES'):
      ds = gdal.Open(filepath)
      srs = ds.GetSpatialRef()
      self.assertIsNotNone(srs)
      self.assertTrue(srs.ExportToWkt().startswith('GEOGCS["WGS 84'))
    with gdal.config_option('GDAL_NETCDF_ASSUME_LONGLAT', 'NO'):
      ds = gdal.Open(filepath)
      self.assertIsNone(ds.GetSpatialRef())

    # test open option and config overrides
    with gdal.config_option('GDAL_NETCDF_ASSUME_LONGLAT', 'YES'):
      ds = gdal.OpenEx(filepath, open_options=['ASSUME_LONGLAT=NO'])
      srs = ds.GetSpatialRef()
      self.assertIsNone(srs)
    with gdal.config_option('GDAL_NETCDF_ASSUME_LONGLAT', 'NO'):
      ds = gdal.OpenEx(filepath, open_options=['ASSUME_LONGLAT=YES'])
      srs = ds.GetSpatialRef()
      self.assertIsNotNone(srs)
      self.assertTrue(srs.ExportToWkt().startswith('GEOGCS["WGS 84'))

  # Check support for writing multi-dimensional files (helper function).
  def netcdf_test_4dfile(self, ofile):
    # Test result file has 8 bands and 0 subdasets (instead of 0 bands and 8
    # subdatasets).
    ds = gdal.Open(ofile)
    self.assertIsNotNone(ds)
    md = ds.GetMetadata('SUBDATASETS')
    subds_count = 0
    if md is not None:
      subds_count = len(md) / 2
    self.assertEqual(ds.RasterCount, 8)
    self.assertEqual(subds_count, 0)

    # TODO: b/430052067 - Add ncdump check if possible

  # Check support for writing multi-dimensional files using CreateCopy().
  def test_netcdf_28(self):
    ifile = self.getTestFilePath('netcdf-4d.nc')
    self.netcdf_test_copy(ifile, 0, None)
    ofile = self.dst_file
    self.netcdf_test_4dfile(ofile)

  # TODO: b/430052067 - test_netcdf_29 - requires gdalwarp

  # Check support for file with nan values (bug #4705).
  def test_netcdf_30(self):
    filepath = self.getTestFilePath('trmm-nan.nc')
    # We don't want to gum up the test stream output with the
    # 'Warning 1: No UNIDATA NC_GLOBAL:Conventions attribute' message.
    with gdal.quiet_errors():
      self.CheckOpen(filepath)
      self.CheckBand(1, 62519)

  # Check if 2x2 file has proper geotransform.
  # 1 pixel (in width or height) still unsupported because we can't get the
  # pixel dimensions.
  def test_netcdf_31(self):
    filepath = self.getTestFilePath('trmm-2x2.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

    ds.GetProjection()

    gt = ds.GetGeoTransform()

    gt1 = -80.0, 0.25, 0.0, -19.5, 0.0, -0.25

    self.assertEqual(gt, gt1)

  # Test NC_UBYTE write/read - netcdf-4 (FORMAT=NC4) only (#5053).
  def test_netcdf_32(self):
    ifile = gdrivers_util.GetTestFilePath('gtiff/byte.tif')

    # test basic read/write
    self.netcdf_test_copy(ifile, 1, 4672, opts=['FORMAT=NC4'])
    self.netcdf_test_copy(ifile, 1, 4672, opts=['FORMAT=NC4C'])

  # TEST NC_UBYTE metadata read - netcdf-4 (FORMAT=NC4) only (#5053).
  def test_netcdf_33(self):
    ifile = self.getTestFilePath('nc_vars.nc')
    self.netcdf_test_copy(ifile, 1, None, opts=['FORMAT=NC4'])
    out_filename = self.dst_file

    self.netcdf_check_vars(out_filename)  # pyrefly: ignore[bad-argument-type]

  # TODO: b/430052067 - test_netcdf_34 - requires external download

  # Test writing a long metadata > 8196 chars (bug #5113).
  def test_netcdf_35(self):
    ifile = self.getTestFilePath('netcdf_fixes.nc')

    self.netcdf_test_copy(ifile, 0, None)
    ofile = self.dst_file

    # test long metadata is copied correctly
    ds = gdal.Open(ofile)
    self.assertIsNotNone(ds)
    md = ds.GetMetadata('')
    self.assertIn('U#bla', md)
    bla = md['U#bla']
    self.assertLen(bla, 9591)
    self.assertEqual(bla[-4:], '_bla')

  # Test for correct geotransform (bug #5114).
  def test_netcdf_36(self):
    ifile = self.getTestFilePath('netcdf_fixes.nc')

    ds = gdal.Open(ifile)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()
    self.assertIsNotNone(gt)
    gt_expected = -3.4987, 0.0025, 0.0, 46.6174, 0.0, -0.0016
    self.assertIterAlmostEqual(gt, gt_expected, delta=1e-4)

  # Test for correct geotransform with longitude wrap.
  def test_netcdf_36_lonwrap(self):
    ifile = self.getTestFilePath('nc_lonwrap.nc')

    ds = gdal.Open(ifile)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()
    self.assertIsNotNone(gt)
    gt_expected = -2.25, 2.5, 0.0, 16.25, 0.0, -2.5
    self.assertEqual(gt, gt_expected)

  # Test for reading gaussian grid (bugs #4513 and #5118).
  def test_netcdf_37(self):
    ifile = self.getTestFilePath('reduce-cgcms.nc')

    with gdal.quiet_errors():
      ds = gdal.Open(ifile)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()
    self.assertIsNotNone(gt)
    gt_expected = (
        -1.875,
        3.75,
        0.0,
        89.01354337620016,
        0.0,
        -3.7088976406750063,
    )
    self.assertEqual(gt, gt_expected)

    md = ds.GetMetadata('GEOLOCATION2')
    self.assertIsNotNone(md)
    self.assertIn('Y_VALUES', md)
    y_vals = md['Y_VALUES']
    self.assertStartsWith(y_vals, '{-87.15909455586265,-83.47893666931698,')
    self.assertEndsWith(y_vals, ',83.47893666931698,87.15909455586265}')

  # Test for correct geotransform of projected data in km units (bug #5118).
  def test_netcdf_38(self):
    ifile = self.getTestFilePath('bug5118.nc')

    with gdal.quiet_errors():
      ds = gdal.Open(ifile)
    self.assertIsNotNone(ds)

    gt = ds.GetGeoTransform()
    self.assertIsNotNone(gt)
    gt_expected = (
        -1659.3478178136488,
        13.545000861672793,
        0.0,
        2330.054725283668,
        0.0,
        -13.54499744233631,
    )
    self.assertEqual(gt, gt_expected)

  # Test VRT and NETCDF:
  def test_netcdf_39(self):
    self.tmp_dir = self.create_tempdir()
    shutil.copy(
        self.getTestFilePath('two_vars_scale_offset.nc'), self.tmp_dir.full_path
    )
    src_ds = gdal.Open(
        f'NETCDF:{self.tmp_dir.full_path}/two_vars_scale_offset.nc:z'
    )
    out_ds = gdal.GetDriverByName('VRT').CreateCopy(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt', src_ds
    )
    del out_ds

    self.CheckOpen(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt',
        check_driver=False,
    )
    self.CheckBand(1, 65463)

    gdal.Unlink(f'{self.tmp_dir.full_path}/two_vars_scale_offset.nc')
    gdal.Unlink(f'{self.tmp_dir.full_path}/netcdf_39.vrt')

    shutil.copy(
        self.getTestFilePath('two_vars_scale_offset.nc'), self.tmp_dir.full_path
    )
    src_ds = gdal.Open(
        f'NETCDF:"{self.tmp_dir.full_path}/two_vars_scale_offset.nc":z'
    )
    out_ds = gdal.GetDriverByName('VRT').CreateCopy(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt', src_ds
    )
    del out_ds

    self.CheckOpen(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt',
        check_driver=False,
    )
    self.CheckBand(1, 65463)

  def test_netcdf_39_absolute(self):
    self.tmp_dir = self.create_tempdir()
    shutil.copy(
        self.getTestFilePath('two_vars_scale_offset.nc'), self.tmp_dir.full_path
    )
    src_ds = gdal.Open(
        f'NETCDF:"{self.tmp_dir.full_path}/two_vars_scale_offset.nc":z'
    )
    gdal.GetDriverByName('VRT').CreateCopy(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt', src_ds
    )

    self.CheckOpen(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt',
        check_driver=False,
    )
    self.CheckBand(1, 65463)

    src_ds = gdal.Open(
        f'NETCDF:"{self.getTestFilePath("two_vars_scale_offset.nc")}":z'
    )
    gdal.GetDriverByName('VRT').CreateCopy(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt', src_ds
    )

    self.CheckOpen(
        f'{self.tmp_dir.full_path}/netcdf_39.vrt',
        check_driver=False,
    )
    self.CheckBand(1, 65463)

  # Check support of reading of chunked bottom-up files.
  def test_netcdf_40(self):
    ifile = self.getTestFilePath('bug5291.nc')
    self.netcdf_test_copy(ifile, 0, None, check_stats=False)

  # Test support for georeferenced file without CF convention.
  def test_netcdf_41(self):
    with gdal.quiet_errors():
      ds = gdal.Open(self.getTestFilePath('byte_no_cf.nc'))
    self.assertEqual(ds.GetGeoTransform(), (440720, 60, 0, 3751320, 0, -60))
    self.assertIn('26711', ds.GetProjectionRef(), ds.GetGeoTransform())

  # Test writing & reading GEOLOCATION array.
  def test_netcdf_42(self):
    src_ds = gdal.GetDriverByName('MEM').Create('', 60, 39, 1)
    sstgeo_path = gdrivers_util.GetTestFilePath('gtiff/sstgeo.tif')
    metadata = [
        'LINE_OFFSET=0',
        'LINE_STEP=1',
        'PIXEL_OFFSET=0',
        'PIXEL_STEP=1',
        (
            'SRS=GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,'
            '298.257223563,AUTHORITY["EPSG","7030"]],TOWGS84[0,0,0,0,0,0,0],'
            'AUTHORITY["EPSG","6326"]],PRIMEM["Greenwich",0,AUTHORITY["EPSG",'
            '"8901"]],UNIT["degree",0.0174532925199433,AUTHORITY["EPSG","9108"'
            ']],AXIS["Lat",NORTH],AXIS["Long",EAST],AUTHORITY["EPSG","4326"]]'
        ),
        'X_BAND=1',
        f'X_DATASET={sstgeo_path}',
        'Y_BAND=2',
        f'Y_DATASET={sstgeo_path}',
    ]
    src_ds.SetMetadata(metadata, 'GEOLOCATION')
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(32631)
    src_ds.SetProjection(sr.ExportToWkt())

    ofile = self.create_tempfile('out.nc').full_path
    self.driver.CreateCopy(ofile, src_ds)

    ds = gdal.Open(ofile)
    got_md = ds.GetMetadata('GEOLOCATION')
    self.assertTrue(got_md['SRS'].startswith('GEOGCRS["WGS 84"'))
    del got_md['SRS']
    self.assertEqual(
        got_md,
        {
            'LINE_OFFSET': '0',
            'X_DATASET': f'NETCDF:"{ofile}":lon',
            'PIXEL_STEP': '1',
            'PIXEL_OFFSET': '0',
            'X_BAND': '1',
            'LINE_STEP': '1',
            'Y_DATASET': f'NETCDF:"{ofile}":lat',
            'Y_BAND': '1',
            'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
        },
    )
    wkt = ds.GetProjectionRef()
    self.assertEqual(ds.GetMetadataItem('transverse_mercator#spatial_ref'), wkt)
    self.assertEqual(ds.GetMetadataItem('transverse_mercator#crs_wkt'), wkt)

    self.CheckOpen(f'NETCDF:"{ofile}":lon')
    self.CheckBand(1, 36043)

    self.CheckOpen(f'NETCDF:"{ofile}":lat')
    self.CheckBand(1, 33501)

  # Test writing & reading GEOLOCATION array with no projected CRS.
  @parameterized.named_parameters(
      ('_writeT_readT', True, True),
      ('_writeT_readF', True, False),
      ('_writeF_readT', False, True),
      ('_writeF_readF', False, False),
  )
  def test_netcdf_geolocation_array_no_srs(self, write_bottomup, read_bottomup):
    lon_filename = '/vsimem/test_netcdf_geolocation_array_no_srs_lon.tif'
    lat_filename = '/vsimem/test_netcdf_geolocation_array_no_srs_lat.tif'
    with gdal.GetDriverByName('GTiff').Create(lon_filename, 3, 2, 1) as lon_ds:
      lon_ds.GetRasterBand(1).WriteRaster(
          0, 0, 3, 2, struct.pack('B' * 6, 10, 11, 12, 13, 14, 15)
      )

    with gdal.GetDriverByName('GTiff').Create(lat_filename, 3, 2, 1) as lat_ds:
      lat_ds.GetRasterBand(1).WriteRaster(
          0, 0, 3, 2, struct.pack('B' * 6, 20, 21, 22, 23, 24, 25)
      )

    src_ds = gdal.GetDriverByName('MEM').Create('', 3, 2, 1)
    src_ds.SetMetadata(
        [
            'LINE_OFFSET=0',
            'LINE_STEP=1',
            'PIXEL_OFFSET=0',
            'PIXEL_STEP=1',
            (
                'SRS=GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",'
                '6378137,298.257223563,AUTHORITY["EPSG","7030"]],TOWGS84[0,'
                '0,0,0,0,0,0,AUTHORITY["EPSG","6326"]],PRIMEM["Greenwich",0,'
                'AUTHORITY["EPSG","8901"]],UNIT["degree",0.0174532925199433,'
                'AUTHORITY["EPSG","9108"]],AXIS["Lat",NORTH],AXIS["Long",EAST],'
                'AUTHORITY["EPSG","4326"]]'
            ),
            'X_BAND=1',
            f'X_DATASET={lon_filename}',
            'Y_BAND=1',
            f'Y_DATASET={lat_filename}',
        ],
        'GEOLOCATION',
    )
    src_ds.GetRasterBand(1).WriteRaster(
        0, 0, 3, 2, struct.pack('B' * 6, 0, 1, 2, 3, 4, 5)
    )

    options = ['WRITE_BOTTOMUP=' + ('YES' if write_bottomup else 'NO')]
    tmp_dir = self.create_tempdir()
    ofile = os.path.join(tmp_dir.full_path, 'out.nc')
    self.driver.CreateCopy(ofile, src_ds, options=options)

    with gdal.Open(ofile) as ds:
      self.assertEqual(
          ds.GetMetadata('GEOLOCATION'),
          {
              'LINE_OFFSET': '0',
              'X_DATASET': f'NETCDF:"{ofile}":lon',
              'PIXEL_STEP': '1',
              'SRS': (
                  'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",'
                  '6378137,298.257223563,AUTHORITY["EPSG","7030"]],'
                  'AUTHORITY["EPSG","6326"]],PRIMEM["Greenwich",0,'
                  'AUTHORITY["EPSG","8901"]],UNIT["degree",'
                  '0.0174532925199433,AUTHORITY["EPSG","9122"]],'
                  'AXIS["Latitude",NORTH],AXIS["Longitude",EAST],'
                  'AUTHORITY["EPSG","4326"]]'
              ),
              'PIXEL_OFFSET': '0',
              'X_BAND': '1',
              'LINE_STEP': '1',
              'Y_DATASET': f'NETCDF:"{ofile}":lat',
              'Y_BAND': '1',
              'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
          },
      )
      self.assertIsNone(ds.GetGeoTransform(can_return_null=True))

    with gdal.config_option(
        'GDAL_NETCDF_BOTTOMUP', 'YES' if read_bottomup else 'NO'
    ):
      with gdal.Open(f'NETCDF:"{ofile}":Band1') as ds:
        got_data = struct.unpack(
            'B' * 6,
            ds.GetRasterBand(1).ReadRaster(0, 0, 3, 2, buf_type=gdal.GDT_Byte),
        )
        if (write_bottomup and not read_bottomup) or (
            not write_bottomup and read_bottomup
        ):
          self.assertEqual(got_data, (3, 4, 5, 0, 1, 2))
        else:
          self.assertEqual(got_data, (0, 1, 2, 3, 4, 5))

      with gdal.Open(f'NETCDF:"{ofile}":lon') as ds:
        got_data = struct.unpack(
            'B' * 6,
            ds.GetRasterBand(1).ReadRaster(0, 0, 3, 2, buf_type=gdal.GDT_Byte),
        )
        if (write_bottomup and not read_bottomup) or (
            not write_bottomup and read_bottomup
        ):
          self.assertEqual(got_data, (13, 14, 15, 10, 11, 12))
        else:
          self.assertEqual(got_data, (10, 11, 12, 13, 14, 15))

      with gdal.Open(f'NETCDF:"{ofile}":lat') as ds:
        got_data = struct.unpack(
            'B' * 6,
            ds.GetRasterBand(1).ReadRaster(0, 0, 3, 2, buf_type=gdal.GDT_Byte),
        )
        if (write_bottomup and not read_bottomup) or (
            not write_bottomup and read_bottomup
        ):
          self.assertEqual(got_data, (23, 24, 25, 20, 21, 22))
        else:
          self.assertEqual(got_data, (20, 21, 22, 23, 24, 25))

    gdal.Unlink(lon_filename)
    gdal.Unlink(lat_filename)

  # Test reading GEOLOCATION array from geotransform (non default).
  def test_netcdf_43(self):
    src_ds = gdal.Open(gdrivers_util.GetTestFilePath('gtiff/byte.tif'))
    ofile = self.create_tempfile('out.nc').full_path
    self.driver.CreateCopy(ofile, src_ds, options=['WRITE_LONLAT=YES'])

    ds = gdal.Open(ofile)
    got_md = ds.GetMetadata('GEOLOCATION')
    self.assertTrue(got_md['SRS'].startswith('GEOGCRS["NAD27",'))
    del got_md['SRS']
    self.assertEqual(
        got_md,
        {
            'LINE_OFFSET': '0',
            'X_DATASET': f'NETCDF:"{ofile}":lon',
            'PIXEL_STEP': '1',
            'PIXEL_OFFSET': '0',
            'X_BAND': '1',
            'LINE_STEP': '1',
            'Y_DATASET': f'NETCDF:"{ofile}":lat',
            'Y_BAND': '1',
            'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
        },
    )

    tmp_ds = gdal.Warp('', ofile, options='-f MEM -geoloc')
    gt = tmp_ds.GetGeoTransform()
    self.assertAlmostEqual(gt[0], -117.3, delta=1)
    self.assertAlmostEqual(gt[3], 33.9, delta=1)

  # Test NC_USHORT/UINT read/write - netcdf-4 only (#6337).
  @parameterized.named_parameters(
      ('_ushort', 'ushort.nc', 18),
      ('_uint', 'uint.nc', 10),
  )
  def test_netcdf_44(self, filename, md5):
    filepath = self.getTestFilePath(filename)
    self.netcdf_test_copy(
        filepath,
        1,
        md5,
        opts=['FORMAT=NC4'],
        check_stats=(filename != 'uint.nc'),
    )

  # Test reading a vector NetCDF 3 file
  def test_netcdf_45(self):
    # Test that a vector cannot be opened in raster-only mode
    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc3.nc'), gdal.OF_RASTER)
    self.assertIsNone(ds)

    # Test that a raster cannot be opened in vector-only mode
    ds = gdal.OpenEx(self.getTestFilePath('cf-bug636.nc'), gdal.OF_VECTOR)
    self.assertIsNone(ds)

    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc3.nc'), gdal.OF_VECTOR)
    lyr = ds.GetLayer(0)
    self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(0).GetName(), 'int32')
    self.assertEqual(
        lyr.GetLayerDefn().GetFieldDefn(0).GetAlternativeName(), ''
    )
    self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(0).GetComment(), '')

    csv_filename = '/vsimem/netcdf_45.csv'
    csvt_filename = '/vsimem/netcdf_45.csvt'
    prj_filename = '/vsimem/netcdf_45.prj'
    with gdal.quiet_errors():
      gdal.VectorTranslate(
          csv_filename,
          ds,
          format='CSV',
          layerCreationOptions=[
              'LINEFORMAT=LF',
              'CREATE_CSVT=YES',
              'GEOMETRY=AS_WKT',
              'STRING_QUOTING=IF_NEEDED',
          ],
      )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = (
        'WKT,int32,int32_explicit_fillValue,float64,float64_explicit_fillValue,string1char,string3chars,twodimstringchar,date,datetime_explicit_fillValue,datetime,int64var,int64var_explicit_fillValue,boolean,boolean_explicit_fillValue,float32,float32_explicit_fillValue,int16,int16_explicit_fillValue,x,byte_field\n"POINT'
        ' Z (1 2'
        ' 3)",1,1,1.23456789012,1.23456789012,x,STR,STR,1970/01/02,2016/02/06'
        ' 12:34:56.789,2016/02/06'
        ' 12:34:56.789,1234567890123,1234567890123,1,1,1.2,1.2,123,12,5,-125\n"POINT'
        ' (1 2)",,,,,,,,,,,,,,,,,,,,\n,,,,,,,,,,,,,,,,,,,,\n'
    )
    self.assertEqual(content, expected_content)

    content = gcore_util.vsi_read_file_as_string(csvt_filename, max_size=10000)
    expected_content = (
        'WKT,Integer,Integer,Real,Real,String(1),String(3),'
        'String,Date,DateTime,DateTime,Integer64,Integer64,Integer(Boolean),'
        'Integer(Boolean),Real(Float32),Real(Float32),Integer(Int16),Integer(Int16),'
        'Real,Integer\n'
    )
    self.assertEqual(content, expected_content)
    gdal.Unlink(csv_filename)
    gdal.Unlink(csvt_filename)
    gdal.Unlink(prj_filename)

  # TODO: b/430052067 - test_netcdf_46 - Requires test_cli_utilities

  # Test reading a vector NetCDF 4 file.
  def test_netcdf_47(self):
    # Test that a vector cannot be opened in raster-only mode.
    with gdal.quiet_errors():
      ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc4.nc'), gdal.OF_RASTER)
    self.assertIsNone(ds)

    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc4.nc'), gdal.OF_VECTOR)

    csv_filename = '/vsimem/netcdf_47.csv'
    csvt_filename = '/vsimem/netcdf_47.csvt'
    prj_filename = '/vsimem/netcdf_47.prj'
    with gdal.quiet_errors():
      gdal.VectorTranslate(
          csv_filename,
          ds,
          format='CSV',
          layerCreationOptions=[
              'LINEFORMAT=LF',
              'CREATE_CSVT=YES',
              'GEOMETRY=AS_WKT',
              'STRING_QUOTING=IF_NEEDED',
          ],
      )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = (
        'WKT,int32,int32_explicit_fillValue,float64,'
        'float64_explicit_fillValue,string3chars,twodimstringchar,date,'
        'datetime,datetime_explicit_fillValue,int64,'
        'int64var_explicit_fillValue,boolean,'
        'boolean_explicit_fillValue,float32,float32_explicit_fillValue,int16,'
        'int16_explicit_fillValue,x,byte_field,ubyte_field,'
        'ubyte_field_explicit_fillValue,ushort_field,'
        'ushort_field_explicit_fillValue,'
        'uint_field,uint_field_explicit_fillValue,uint64_field,'
        'uint64_field_explicit_fillValue\n'
        '"POINT Z (1 2 3)",1,1,1.23456789012,1.23456789012,STR,STR,'
        '1970/01/02,2016/02/06 12:34:56.789,2016/02/06 12:34:56.789,'
        '1234567890123,,1,1,1.2,1.2,123,12,5,-125,254,255,65534,65535,'
        '4000000000,4294967295,1234567890123,\n'
        '"POINT (1 2)",,,,,,,,,,,,,,,,,,,,,,,,,,,\n'
        ',,,,,,,,,,,,,,,,,,,,,,,,,,,\n'
    )
    self.assertEqual(content, expected_content)

    content = gcore_util.vsi_read_file_as_string(csvt_filename, max_size=10000)
    expected_content = (
        'WKT,Integer,Integer,Real,Real,String(3),String,Date,'
        'DateTime,DateTime,Integer64,Integer64,Integer(Boolean),'
        'Integer(Boolean),Real(Float32),Real(Float32),Integer(Int16),'
        'Integer(Int16),Real,Integer,Integer,'
        'Integer,Integer,Integer,Integer64,Integer64,Real,Real\n'
    )
    self.assertEqual(content, expected_content)
    gdal.Unlink(csv_filename)
    gdal.Unlink(csvt_filename)
    gdal.Unlink(prj_filename)

  # Test reading a vector NetCDF 3 file without any geometry.
  def test_netcdf_48(self):
    with gdal.quiet_errors():
      ds = gdal.OpenEx(
          self.getTestFilePath('test_ogr_no_xyz_var.nc'), gdal.OF_VECTOR
      )
    lyr = ds.GetLayer(0)
    self.assertEqual(lyr.GetGeomType(), ogr.wkbNone)
    f = lyr.GetNextFeature()
    self.assertEqual(f['int32'], 1)

  # Test reading a vector NetCDF 3 file with X,Y,Z vars as float.
  def test_netcdf_49(self):
    with gdal.quiet_errors():
      ds = gdal.OpenEx(
          self.getTestFilePath('test_ogr_xyz_float.nc'), gdal.OF_VECTOR
      )
      csv_filename = '/vsimem/netcdf_49.csv'
      gdal.VectorTranslate(
          csv_filename,
          ds,
          format='CSV',
          layerCreationOptions=[
              'LINEFORMAT=LF',
              'GEOMETRY=AS_WKT',
              'STRING_QUOTING=IF_NEEDED',
          ],
      )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = """WKT,int32
"POINT Z (1 2 3)",1
"POINT (1 2)",
,
"""
    self.assertEqual(content, expected_content)
    gdal.Unlink(csv_filename)

  # Test reading a vector NetCDF file with featureType=trajectory and
  # Conventions="CF-1.8" (fix for https://github.com/OSGeo/gdal/issues/7550).
  def test_netcdf_read_trajectory(self):
    ds = gdal.OpenEx(self.getTestFilePath('trajectory.nc'), gdal.OF_VECTOR)
    lyr = ds.GetLayer(0)
    f = lyr.GetNextFeature()
    self.assertEqual(f['TEMP'], 8399)
    self.assertAlmostEqual(f['TIME'], 21877.1309026852)
    self.assertAlmostEqual(f.GetGeometryRef().GetX(), -0.001000000047497)
    self.assertAlmostEqual(f.GetGeometryRef().GetY(), 64.665657043457)
    self.assertAlmostEqual(f.GetGeometryRef().GetZ(), 4)

  # Test creating a vector NetCDF 3 file with WKT geometry field.
  def test_netcdf_50(self):
    ds = gdal.OpenEx(
        gdrivers_util.GetTestFilePath('../../ogr/testdata/shape/poly/poly.shp'),
        gdal.OF_VECTOR,
    )
    ofile = self.create_tempfile('out.nc').full_path
    with gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        layerCreationOptions=['WKT_DEFAULT_WIDTH=1'],
        datasetCreationOptions=['GEOMETRY_ENCODING=WKT'],
    ) as out_ds:
      src_lyr = ds.GetLayer(0)
      src_lyr.ResetReading()
      out_lyr = out_ds.GetLayer(0)
      out_lyr.ResetReading()
      src_f = src_lyr.GetNextFeature()
      out_f = out_lyr.GetNextFeature()
      src_f.SetFID(-1)
      out_f.SetFID(-1)
      src_json = src_f.ExportToJson()
      out_json = out_f.ExportToJson()
      self.assertEqual(src_json, out_json)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as out_ds:
      out_lyr = out_ds.GetLayer(0)
      srs = out_lyr.GetSpatialRef().ExportToWkt()
      self.assertIn('PROJCS["OSGB', srs)
      out_f = out_lyr.GetNextFeature()
      out_f.SetFID(-1)
      out_json = out_f.ExportToJson()
      self.assertEqual(src_json, out_json)

  # Test creating a vector NetCDF 3 file with X,Y,Z fields
  def test_netcdf_51(self):
    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc3.nc'), gdal.OF_VECTOR)
    ofile = self.create_tempfile('out.nc').full_path
    # Test autogrow of string fields
    gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        layerCreationOptions=['STRING_DEFAULT_WIDTH=1'],
        datasetCreationOptions=['GEOMETRY_ENCODING=WKT'],
    )

    csv_filename = '/vsimem/netcdf_51.csv'
    csvt_filename = '/vsimem/netcdf_51.csvt'
    prj_filename = '/vsimem/netcdf_51.prj'
    with gdal.quiet_errors():
      with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
        gdal.VectorTranslate(
            csv_filename,
            ds,
            format='CSV',
            layerCreationOptions=[
                'LINEFORMAT=LF',
                'CREATE_CSVT=YES',
                'GEOMETRY=AS_WKT',
                'STRING_QUOTING=IF_NEEDED',
            ],
            datasetCreationOptions=['GEOMETRY_ENCODING=WKT'],
        )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = (
        'WKT,int32,int32_explicit_fillValue,float64,'
        'float64_explicit_fillValue,string1char,string3chars,twodimstringchar,'
        'date,datetime_explicit_fillValue,datetime,int64var,'
        'int64var_explicit_fillValue,boolean,boolean_explicit_fillValue,'
        'float32,float32_explicit_fillValue,int16,int16_explicit_fillValue,'
        'x,byte_field\n'
        '"POINT Z (1 2 3)",1,1,1.23456789012,1.23456789012,x,STR,STR,'
        '1970/01/02,2016/02/06 12:34:56.789,2016/02/06 12:34:56.789,'
        '1234567890123,1234567890123,1,1,1.2,1.2,123,12,5,-125\n'
        '"POINT Z (1 2 0)",,,,,,,,,,,,,,,,,,,,\n'
        ',,,,,,,,,,,,,,,,,,,,\n'
    )
    self.assertEqual(content, expected_content)

    content = gcore_util.vsi_read_file_as_string(csvt_filename, max_size=10000)
    expected_content = (
        'WKT,Integer,Integer,Real,Real,String(1),String(3),'
        'String,Date,DateTime,DateTime,Integer64,Integer64,Integer(Boolean),'
        'Integer(Boolean),Real(Float32),Real(Float32),Integer(Int16),'
        'Integer(Int16),Real,Integer\n'
    )
    self.assertEqual(content, expected_content)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
      lyr = ds.GetLayer(0)
      lyr.CreateField(ogr.FieldDefn('extra', ogr.OFTInteger))
      lyr.CreateField(ogr.FieldDefn('extra_str', ogr.OFTString))
      f = lyr.GetNextFeature()
      self.assertIsNotNone(f)
      f['extra'] = 5
      f['extra_str'] = 'foobar'
      self.assertEqual(lyr.CreateFeature(f), 0)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
      lyr = ds.GetLayer(0)
      f = lyr.GetFeature(lyr.GetFeatureCount())
      self.assertEqual(f['int32'], 1)
      self.assertEqual(f['extra'], 5)
      self.assertEqual(f['extra_str'], 'foobar')

    # TODO: b/430052067 - Port netcdf_cf checks if possible

    gdal.Unlink(csv_filename)
    gdal.Unlink(csvt_filename)
    gdal.Unlink(prj_filename)

  # Test creating a vector NetCDF 3 file with X,Y,Z fields with
  # WRITE_GDAL_TAGS=NO.
  def test_netcdf_51_no_gdal_tags(self):
    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc3.nc'), gdal.OF_VECTOR)
    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        datasetCreationOptions=['WRITE_GDAL_TAGS=NO', 'GEOMETRY_ENCODING=WKT'],
    )

    csv_filename = '/vsimem/netcdf_51_no_gdal_tags.csv'
    csvt_filename = '/vsimem/netcdf_51_no_gdal_tags.csvt'
    prj_filename = '/vsimem/netcdf_51_no_gdal_tags.prj'
    with gdal.quiet_errors():
      with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
        gdal.VectorTranslate(
            csv_filename,
            ds,
            format='CSV',
            layerCreationOptions=[
                'LINEFORMAT=LF',
                'CREATE_CSVT=YES',
                'GEOMETRY=AS_WKT',
                'STRING_QUOTING=IF_NEEDED',
            ],
        )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = (
        'WKT,int32,int32_explicit_fillValue,float64,'
        'float64_explicit_fillValue,string1char,string3chars,twodimstringchar,'
        'date,datetime_explicit_fillValue,datetime,int64var,'
        'int64var_explicit_fillValue,boolean,boolean_explicit_fillValue,'
        'float32,float32_explicit_fillValue,int16,'
        'int16_explicit_fillValue,x1,byte_field\n'
        '"POINT Z (1 2 3)",1,1,1.23456789012,1.23456789012,x,STR,STR,'
        '1970/01/02,2016/02/06 12:34:56.789,2016/02/06 12:34:56.789,'
        '1234567890123,1234567890123,1,1,1.2,1.2,123,12,5,-125\n'
        '"POINT Z (1 2 0)",,,,,,,,,,,,,,,,,,,,\n'
        ',,,,,,,,,,,,,,,,,,,,\n'
    )
    self.assertEqual(content, expected_content)

    content = gcore_util.vsi_read_file_as_string(csvt_filename, max_size=10000)
    expected_content = (
        'WKT,Integer,Integer,Real,Real,String(1),String(3),'
        'String(10),Date,DateTime,DateTime,Real,Real,Integer,Integer,'
        'Real(Float32),Real(Float32),Integer(Int16),Integer(Int16),Real,'
        'Integer\n'
    )
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)
    gdal.Unlink(csvt_filename)
    gdal.Unlink(prj_filename)

  # Test creating a vector NetCDF 4 file with X,Y,Z fields.
  def test_netcdf_52(self):
    if gdal.GetDriverByName('CSV') is None:
      self.skipTest('CSV driver not available')

    if self.driver.GetMetadataItem('NETCDF_VERSION') == '4.7.0':
      self.skipTest(
          'buggy netCDF version: https://github.com/Unidata/netcdf-c/pull/1442'
      )

    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc4.nc'), gdal.OF_VECTOR)
    self.assertIsNotNone(ds)
    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4', 'GEOMETRY_ENCODING=WKT'],
    )

    csv_filename = '/vsimem/netcdf_52.csv'
    csvt_filename = '/vsimem/netcdf_52.csvt'
    prj_filename = '/vsimem/netcdf_52.prj'
    with gdal.quiet_errors():
      with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
        self.assertIsNotNone(ds)
        gdal.VectorTranslate(
            csv_filename,
            ds,
            format='CSV',
            layerCreationOptions=[
                'LINEFORMAT=LF',
                'CREATE_CSVT=YES',
                'GEOMETRY=AS_WKT',
                'STRING_QUOTING=IF_NEEDED',
            ],
        )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = (
        'WKT,int32,int32_explicit_fillValue,float64,'
        'float64_explicit_fillValue,string3chars,twodimstringchar,date,'
        'datetime,datetime_explicit_fillValue,int64,'
        'int64var_explicit_fillValue,boolean,'
        'boolean_explicit_fillValue,float32,float32_explicit_fillValue,int16,'
        'int16_explicit_fillValue,x,byte_field,ubyte_field,'
        'ubyte_field_explicit_fillValue,ushort_field,'
        'ushort_field_explicit_fillValue,uint_field,'
        'uint_field_explicit_fillValue,uint64_field,'
        'uint64_field_explicit_fillValue\n'
        '"POINT Z (1 2 3)",1,1,1.23456789012,1.23456789012,STR,STR,'
        '1970/01/02,2016/02/06 12:34:56.789,2016/02/06 12:34:56.789,'
        '1234567890123,,1,1,1.2,1.2,123,12,5,-125,254,255,65534,65535,'
        '4000000000,4294967295,1234567890123,\n'
        '"POINT Z (1 2 0)",,,,,,,,,,,,,,,,,,,,,,,,,,,\n'
        ',,,,,,,,,,,,,,,,,,,,,,,,,,,\n'
    )
    self.assertEqual(content, expected_content)

    content = gcore_util.vsi_read_file_as_string(csvt_filename, max_size=10000)
    expected_content = (
        'WKT,Integer,Integer,Real,Real,String(3),String,Date,'
        'DateTime,DateTime,Integer64,Integer64,Integer(Boolean),'
        'Integer(Boolean),Real(Float32),Real(Float32),Integer(Int16),'
        'Integer(Int16),Real,Integer,Integer,'
        'Integer,Integer,Integer,Integer64,Integer64,Real,Real\n'
    )
    self.assertEqual(content, expected_content)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      lyr.CreateField(ogr.FieldDefn('extra', ogr.OFTInteger))
      f = lyr.GetNextFeature()
      self.assertIsNotNone(f)
      f['extra'] = 5
      self.assertEqual(lyr.CreateFeature(f), 0)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      f = lyr.GetFeature(lyr.GetFeatureCount())
      self.assertIsNotNone(f)
      self.assertEqual(f['int32'], 1)
      self.assertEqual(f['extra'], 5)

    # TODO: b/430052067 - Port netcdf_cf checks if possible

    gdal.Unlink(csv_filename)
    gdal.Unlink(csvt_filename)
    gdal.Unlink(prj_filename)

  # Test creating a vector NetCDF 4 file with WKT geometry field.
  def test_netcdf_53(self):
    ds = gdal.OpenEx(
        gdrivers_util.GetTestFilePath('../../ogr/testdata/shape/poly/poly.shp'),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(ds)
    ofile = self.create_tempfile('out.nc').full_path
    with gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4', 'GEOMETRY_ENCODING=WKT'],
    ) as out_ds:
      self.assertIsNotNone(out_ds)
      src_lyr = ds.GetLayer(0)
      src_lyr.ResetReading()
      out_lyr = out_ds.GetLayer(0)
      out_lyr.ResetReading()
      src_f = src_lyr.GetNextFeature()
      out_f = out_lyr.GetNextFeature()
      src_f.SetFID(-1)
      out_f.SetFID(-1)
      src_json = src_f.ExportToJson()
      out_json = out_f.ExportToJson()
      self.assertEqual(src_json, out_json)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as out_ds:
      self.assertIsNotNone(out_ds)
      out_lyr = out_ds.GetLayer(0)
      srs = out_lyr.GetSpatialRef().ExportToWkt()
      self.assertIn('PROJCS["OSGB', srs)
      out_f = out_lyr.GetNextFeature()
      out_f.SetFID(-1)
      out_json = out_f.ExportToJson()
      self.assertEqual(src_json, out_json)

  # Test appending to a vector NetCDF 4 file with unusual types
  # (ubyte, ushort...).
  def test_netcdf_54(self):
    self.assertNotEqual(self.driver.GetMetadataItem('NETCDF_VERSION'), '4.7.0')

    ofile = self.create_tempfile('out.nc').full_path
    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc4.nc'), gdal.OF_VECTOR)
    self.assertIsNotNone(ds)
    gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4', 'GEOMETRY_ENCODING=WKT'],
    )

    with gdal.OpenEx(ofile, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      f = lyr.GetNextFeature()
      self.assertIsNotNone(f)
      f['int32'] += 1
      f.SetFID(-1)
      src_json = f.ExportToJson()
      self.assertEqual(lyr.CreateFeature(f), 0)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      f = lyr.GetFeature(lyr.GetFeatureCount())
      self.assertIsNotNone(f)
      f.SetFID(-1)
      out_json = f.ExportToJson()

    self.assertEqual(src_json, out_json)

  # Test auto-grow of bidimensional char variables in a vector NetCDF 4 file.
  def test_netcdf_55(self):
    ofile = self.create_tempfile('out.nc').full_path
    ds = gdal.OpenEx(self.getTestFilePath('test_ogr_nc4.nc'), gdal.OF_VECTOR)
    self.assertIsNotNone(ds)
    gdal.VectorTranslate(
        ofile,
        ds,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4', 'GEOMETRY_ENCODING=WKT'],
    )

    with gdal.OpenEx(ofile, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      f = lyr.GetNextFeature()
      self.assertIsNotNone(f)
      f['twodimstringchar'] = 'abcd'
      f.SetFID(-1)
      src_json = f.ExportToJson()
      self.assertEqual(lyr.CreateFeature(f), 0)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      f = lyr.GetFeature(lyr.GetFeatureCount())
      self.assertIsNotNone(f)
      f.SetFID(-1)
      out_json = f.ExportToJson()

    self.assertEqual(src_json, out_json)

  # Test truncation of bidimensional char variables and WKT in a vector
  # NetCDF 3 file
  def test_netcdf_56(self):
    ofile = self.create_tempfile('out.nc').full_path
    with ogr.GetDriverByName(self.driver_name).CreateDataSource(
        ofile, options=['GEOMETRY_ENCODING=WKT']
    ) as ds:
      self.assertIsNotNone(ds)
      # Test auto-grow of WKT field
      lyr = ds.CreateLayer(
          'out',
          options=[
              'AUTOGROW_STRINGS=NO',
              'STRING_DEFAULT_WIDTH=5',
              'WKT_DEFAULT_WIDTH=5',
          ],
      )
      self.assertEqual(lyr.GetDataset().GetDescription(), ds.GetDescription())
      lyr.CreateField(ogr.FieldDefn('txt'))
      f = ogr.Feature(lyr.GetLayerDefn())
      f['txt'] = '0123456789'
      f.SetGeometry(ogr.CreateGeometryFromWkt('POINT (1 2)'))
      with gdal.quiet_errors():
        ret = lyr.CreateFeature(f)
      self.assertEqual(ret, 0)

    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetDataset().GetDescription(), ds.GetDescription())
      f = lyr.GetFeature(lyr.GetFeatureCount())
      self.assertIsNotNone(f)
      if f['txt'] != '01234' or f.GetGeometryRef() is not None:
        f.DumpReadable()
        self.fail('Feature content mismatch')

  # Test OGR field alternative name and comment.
  def test_netcdf_ogr_field_alternative_name_comment(self):
    filename = self.create_tempfile('out.nc').full_path

    with ogr.GetDriverByName(self.driver_name).CreateDataSource(
        filename, options=['GEOMETRY_ENCODING=WKT']
    ) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.CreateLayer('test')

      fld_defn = ogr.FieldDefn('id', ogr.OFTInteger)
      fld_defn.SetAlternativeName('identifier')
      fld_defn.SetComment('this is an identifier')
      lyr.CreateField(fld_defn)

      fld_defn = ogr.FieldDefn('fld2', ogr.OFTInteger)
      fld_defn.SetAlternativeName(
          'not compatible of standard_name. will be put in long_name,'
          ' and read back as comment'
      )
      lyr.CreateField(fld_defn)

      fld_defn = ogr.FieldDefn('fld3', ogr.OFTInteger)
      fld_defn.SetComment('comment of field 3')
      lyr.CreateField(fld_defn)

      fld_defn = ogr.FieldDefn('fld4', ogr.OFTInteger)
      lyr.CreateField(fld_defn)

    with ogr.Open(filename) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(0).GetName(), 'id')
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(0).GetAlternativeName(), 'identifier'
      )
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(0).GetComment(),
          'this is an identifier',
      )

      self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(1).GetName(), 'fld2')
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(1).GetAlternativeName(), ''
      )
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(1).GetComment(),
          'not compatible of standard_name. will be put in long_name,'
          ' and read back as comment',
      )

      self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(2).GetName(), 'fld3')
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(2).GetAlternativeName(), ''
      )
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(2).GetComment(), 'comment of field 3'
      )

      self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(3).GetName(), 'fld4')
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(3).GetAlternativeName(), ''
      )
      self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(3).GetComment(), '')

  # Test one layer per file creation.
  def test_netcdf_57(self):
    options = ['MULTIPLE_LAYERS=SEPARATE_FILES', 'GEOMETRY_ENCODING=WKT']
    with gdal.quiet_errors():
      ds = ogr.GetDriverByName(self.driver_name).CreateDataSource(
          '/not_existing_dir/invalid_subdir',
          options=options,
      )
    self.assertIsNone(ds)

    tempdir = self.create_tempdir()
    ofile = os.path.join(tempdir.full_path, 'out')
    with ogr.GetDriverByName(self.driver_name).CreateDataSource(
        ofile,
        options=options,
    ) as ds:
      self.assertIsNotNone(ds)
      for ilayer in range(2):
        lyr = ds.CreateLayer('lyr%d' % ilayer)
        lyr.CreateField(ogr.FieldDefn('lyr_id', ogr.OFTInteger))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['lyr_id'] = ilayer
        lyr.CreateFeature(f)

    for ilayer in range(2):
      with ogr.Open(os.path.join(ofile, 'lyr%d.nc' % ilayer)) as ds:
        self.assertIsNotNone(ds)
        lyr = ds.GetLayer(0)
        f = lyr.GetNextFeature()
        self.assertEqual(f['lyr_id'], ilayer)

  # Test one layer per group (NC4).
  def test_netcdf_58(self):
    ofile = self.create_tempfile('out.nc').full_path

    with ogr.GetDriverByName(self.driver_name).CreateDataSource(
        ofile,
        options=[
            'FORMAT=NC4',
            'MULTIPLE_LAYERS=SEPARATE_GROUPS',
            'GEOMETRY_ENCODING=WKT',
        ],
    ) as ds:
      self.assertIsNotNone(ds)
      for ilayer in range(2):
        # Make sure auto-grow will happen to test this works well with
        # multiple groups
        lyr = ds.CreateLayer(
            'lyr%d' % ilayer,
            geom_type=ogr.wkbNone,
            options=['USE_STRING_IN_NC4=NO', 'STRING_DEFAULT_WIDTH=1'],
        )
        lyr.CreateField(ogr.FieldDefn('lyr_id', ogr.OFTString))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['lyr_id'] = 'lyr_%d' % ilayer
        lyr.CreateFeature(f)

    with ogr.Open(ofile) as ds:
      self.assertIsNotNone(ds)
      for ilayer in range(2):
        lyr = ds.GetLayer(ilayer)
        f = lyr.GetNextFeature()
        self.assertEqual(f['lyr_id'], 'lyr_%d' % ilayer)

  # check for UnitType set/get.
  def test_netcdf_59(self):
    # get
    with gdal.Open(self.getTestFilePath('unittype.nc')) as ds:
      self.assertIsNotNone(ds)

      unit = ds.GetRasterBand(1).GetUnitType()
      self.assertEqual(unit, 'm/s', 'Incorrect unit(%s)' % unit)

    # set
    self.CheckOpen(self.getTestFilePath('unittype.nc'))
    self.CheckBand(1, 20)  # used to be 4672
    self.CheckSetUnitType()

  # Test reading a "Indexed ragged array representation of profiles" v1.6.0 H3.5
  # http://cfconventions.org/cf-conventions/v1.6.0/cf-conventions.html#_indexed_ragged_array_representation_of_profiles
  def test_netcdf_60(self):
    # Test that a vector cannot be opened in raster-only mode
    ds = gdal.OpenEx(self.getTestFilePath('profile.nc'), gdal.OF_RASTER)
    self.assertIsNone(ds)

    ds = gdal.OpenEx(self.getTestFilePath('profile.nc'), gdal.OF_VECTOR)
    self.assertIsNotNone(ds)

    csv_filename = '/vsimem/netcdf_60.csv'
    with gdal.quiet_errors():
      gdal.VectorTranslate(
          csv_filename,
          ds,
          format='CSV',
          layerCreationOptions=[
              'LINEFORMAT=LF',
              'GEOMETRY=AS_WKT',
              'STRING_QUOTING=IF_NEEDED',
          ],
      )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = """WKT,profile,id,station,foo
"POINT Z (2 49 100)",1,1,Palo Alto,bar
"POINT Z (3 50 50)",2,2,Santa Fe,baz
"POINT Z (2 49 200)",1,3,Palo Alto,baw
"POINT Z (3 50 100)",2,4,Santa Fe,baz2
"""
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)

  # Test appending to a "Indexed ragged array representation of profiles"
  # v1.6.0 H3.5.
  def test_netcdf_61(self):
    if gdal.GetDriverByName('CSV') is None:
      self.skipTest('CSV driver not available')

    ofile = self.create_tempfile('out.nc').full_path
    with gdal.OpenEx(
        self.getTestFilePath('profile.nc'), gdal.OF_VECTOR
    ) as src_ds:
      self.assertIsNotNone(src_ds)
      # Create the initial file
      with gdal.VectorTranslate(
          ofile,
          src_ds,
          format=self.driver_name,
          accessMode='append',
      ) as ds:
        self.assertIsNotNone(ds)
        lyr = ds.GetLayer(0)
        self.assertIsNotNone(lyr)
        src_lyr = src_ds.GetLayer(0)
        self.assertIsNotNone(src_lyr)

        for feature in src_lyr:
          lyr.CreateFeature(feature)

    csv_filename = '/vsimem/netcdf_61.csv'
    # Verify
    with gdal.OpenEx(ofile, gdal.OF_VECTOR) as ds:
      gdal.VectorTranslate(
          csv_filename,
          ds,
          format='CSV',
          layerCreationOptions=[
              'LINEFORMAT=LF',
              'GEOMETRY=AS_WKT',
              'STRING_QUOTING=IF_NEEDED',
          ],
      )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)
    expected_content = """WKT,profile,id,station,foo
"POINT Z (2 49 100)",1,1,Palo Alto,bar
"POINT Z (3 50 50)",2,2,Santa Fe,baz
"POINT Z (2 49 200)",1,3,Palo Alto,baw
"POINT Z (3 50 100)",2,4,Santa Fe,baz2
"POINT Z (2 49 100)",1,1,Palo Alto,bar
"POINT Z (3 50 50)",2,2,Santa Fe,baz
"POINT Z (2 49 200)",1,3,Palo Alto,baw
"POINT Z (3 50 100)",2,4,Santa Fe,baz2
"""
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)
    gdal.Unlink(ofile)

  # Test creating a "Indexed ragged array representation of profiles"
  # v1.6.0 H3.5
  def test_netcdf_62(self):
    if gdal.GetDriverByName('CSV') is None:
      self.skipTest('CSV driver not available')

    ofile = self.create_tempfile('out.nc').full_path

    csv_filename = '/vsimem/netcdf_62.csv'
    ds = gdal.VectorTranslate(
        ofile,
        self.getTestFilePath('profile.nc'),
        format=self.driver_name,
        layerCreationOptions=[
            'FEATURE_TYPE=PROFILE',
            'PROFILE_DIM_INIT_SIZE=1',
            'PROFILE_VARIABLES=station',
        ],
        datasetCreationOptions=['GEOMETRY_ENCODING=WKT'],
    )
    gdal.VectorTranslate(
        csv_filename,
        ds,
        format='CSV',
        layerCreationOptions=[
            'LINEFORMAT=LF',
            'GEOMETRY=AS_WKT',
            'STRING_QUOTING=IF_NEEDED',
        ],
    )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)

    expected_content = """WKT,profile,id,station,foo
"POINT Z (2 49 100)",1,1,Palo Alto,bar
"POINT Z (3 50 50)",2,2,Santa Fe,baz
"POINT Z (2 49 200)",1,3,Palo Alto,baw
"POINT Z (3 50 100)",2,4,Santa Fe,baz2
"""
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)

    self.assertTrue(netcdf_have_ncdump())
    hdr = netcdf_ncdump(ofile)
    self.assertIn('profile = 2', hdr)
    self.assertIn('record = UNLIMITED', hdr)
    self.assertIn('profile:cf_role = "profile_id"', hdr)
    self.assertIn('parentIndex:instance_dimension = "profile"', hdr)
    self.assertIn(':featureType = "profile"', hdr)
    self.assertIn('char station(profile', hdr)
    self.assertIn('char foo(record', hdr)

  # Test creating a NC4 "Indexed ragged array representation of profiles"
  # v1.6.0 H3.5
  def test_netcdf_63(self):
    if gdal.GetDriverByName('CSV') is None:
      self.skipTest('CSV driver not available')

    ofile = self.create_tempfile('out.nc').full_path

    shutil.copy(self.getTestFilePath('profile.nc'), ofile)
    csv_filename = '/vsimem/netcdf_63.csv'
    ds = gdal.VectorTranslate(
        ofile,
        self.getTestFilePath('profile.nc'),
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4', 'GEOMETRY_ENCODING=WKT'],
        layerCreationOptions=[
            'FEATURE_TYPE=PROFILE',
            'USE_STRING_IN_NC4=NO',
            'STRING_DEFAULT_WIDTH=1',
        ],
    )
    gdal.VectorTranslate(
        csv_filename,
        ds,
        format='CSV',
        layerCreationOptions=[
            'LINEFORMAT=LF',
            'GEOMETRY=AS_WKT',
            'STRING_QUOTING=IF_NEEDED',
        ],
    )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)

    expected_content = """WKT,profile,id,station,foo
"POINT Z (2 49 100)",1,1,Palo Alto,bar
"POINT Z (3 50 50)",2,2,Santa Fe,baz
"POINT Z (2 49 200)",1,3,Palo Alto,baw
"POINT Z (3 50 100)",2,4,Santa Fe,baz2
"""
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)

    del ds

    self.assertTrue(netcdf_have_ncdump())
    hdr = netcdf_ncdump(ofile)
    self.assertIn('profile = UNLIMITED', hdr)
    self.assertIn('record = UNLIMITED', hdr)
    self.assertIn('profile:cf_role = "profile_id"', hdr)
    self.assertIn('parentIndex:instance_dimension = "profile"', hdr)
    self.assertIn(':featureType = "profile"', hdr)
    self.assertIn('char station(record', hdr)

    gdal.Unlink(ofile)

  # Test creating a "Indexed ragged array representation of profiles"
  # v1.6.0 H3.5 but without a profile field.
  def test_netcdf_64(self):
    if gdal.GetDriverByName('CSV') is None:
      self.skipTest('CSV driver not available')

    ofile = self.create_tempfile('out.nc').full_path

    csv_filename = '/vsimem/netcdf_64.csv'
    gdal.VectorTranslate(
        ofile,
        self.getTestFilePath('profile.nc'),
        format=self.driver_name,
        selectFields=['id', 'station', 'foo'],
        layerCreationOptions=[
            'FEATURE_TYPE=PROFILE',
            'PROFILE_DIM_NAME=profile_dim',
            'PROFILE_DIM_INIT_SIZE=1',
            'LEGACY=WKT',
        ],
        datasetCreationOptions=['GEOMETRY_ENCODING=WKT'],
    )
    gdal.VectorTranslate(
        csv_filename,
        ofile,
        format='CSV',
        layerCreationOptions=[
            'LINEFORMAT=LF',
            'GEOMETRY=AS_WKT',
            'STRING_QUOTING=IF_NEEDED',
        ],
    )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)

    expected_content = """WKT,profile_dim,id,station,foo
"POINT Z (2 49 100)",0,1,Palo Alto,bar
"POINT Z (3 50 50)",1,2,Santa Fe,baz
"POINT Z (2 49 200)",0,3,Palo Alto,baw
"POINT Z (3 50 100)",1,4,Santa Fe,baz2
"""
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)
    gdal.Unlink(ofile)

  # Test creating a NC4 file with empty string fields / WKT fields
  # (they must be filled as empty strings to avoid crashes in netcdf lib)
  def test_netcdf_65(self):
    ofile = self.create_tempfile('out.nc').full_path

    with ogr.GetDriverByName(self.driver_name).CreateDataSource(
        ofile, options=['FORMAT=NC4', 'GEOMETRY_ENCODING=WKT']
    ) as ds:
      lyr = ds.CreateLayer('test')
      lyr.CreateField(ogr.FieldDefn('str', ogr.OFTString))
      f = ogr.Feature(lyr.GetLayerDefn())
      lyr.CreateFeature(f)

    with ogr.Open(ofile) as ds:
      lyr = ds.GetLayer(0)
      f = lyr.GetNextFeature()
      self.assertEqual(f['str'], '')
    gdal.Unlink(ofile)

  # Test creating a "Indexed ragged array representation of profiles"
  # v1.6.0 H3.5 from a config file
  def test_netcdf_66(self):
    if gdal.GetDriverByName('CSV') is None:
      self.skipTest('CSV driver not available')

    ofile = self.create_tempfile('out.nc').full_path

    # First trying with no so good configs
    with gdal.quiet_errors():
      gdal.VectorTranslate(
          ofile,
          self.getTestFilePath('profile.nc'),
          format=self.driver_name,
          datasetCreationOptions=['CONFIG_FILE=not_existing'],
      )

    with gdal.quiet_errors():
      gdal.VectorTranslate(
          ofile,
          self.getTestFilePath('profile.nc'),
          format=self.driver_name,
          datasetCreationOptions=['CONFIG_FILE=<Configuration>'],
      )

    myconfig = """<Configuration>
    <!-- comment -->
    <unrecognized_elt/>
    <DatasetCreationOption/>
    <DatasetCreationOption name="x"/>
    <DatasetCreationOption value="x"/>
    <LayerCreationOption/>
    <LayerCreationOption name="x"/>
    <LayerCreationOption value="x"/>
    <Attribute/>
    <Attribute name="foo"/>
    <Attribute value="foo"/>
    <Attribute name="foo" value="bar" type="unsupported"/>
    <Field/>
    <Field name="x">
        <!-- comment -->
        <unrecognized_elt/>
    </Field>
    <Field name="station" main_dim="non_existing"/>
    <Layer/>
    <Layer name="x">
        <!-- comment -->
        <unrecognized_elt/>
        <LayerCreationOption/>
        <LayerCreationOption name="x"/>
        <LayerCreationOption value="x"/>
        <Attribute/>
        <Attribute name="foo"/>
        <Attribute value="foo"/>
        <Attribute name="foo" value="bar" type="unsupported"/>
        <Field/>
    </Layer>
</Configuration>
"""

    with gdal.quiet_errors():
      gdal.VectorTranslate(
          ofile,
          self.getTestFilePath('profile.nc'),
          format=self.driver_name,
          datasetCreationOptions=[
              'CONFIG_FILE=' + myconfig,
              'GEOMETRY_ENCODING=WKT',
          ],
      )

    # Now with a correct configuration
    myconfig = """<Configuration>
    <DatasetCreationOption name="WRITE_GDAL_TAGS" value="NO"/>
    <LayerCreationOption name="STRING_DEFAULT_WIDTH" value="1"/>
    <Attribute name="foo" value="bar"/>
    <Attribute name="foo2" value="bar2"/>
    <Field name="id">
        <Attribute name="my_extra_attribute" value="5.23" type="double"/>
    </Field>
    <Field netcdf_name="lon"> <!-- edit predefined variable -->
        <Attribute name="my_extra_lon_attribute" value="foo"/>
    </Field>
    <Layer name="profile" netcdf_name="my_profile">
        <LayerCreationOption name="FEATURE_TYPE" value="PROFILE"/>
        <LayerCreationOption name="RECORD_DIM_NAME" value="obs"/>
        <Attribute name="foo" value="123" type="integer"/> \
<!-- override global one -->
        <Field name="station" netcdf_name="my_station" main_dim="obs">
            <Attribute name="long_name" value="my station attribute"/>
        </Field>
        <Field netcdf_name="lat"> <!-- edit predefined variable -->
            <Attribute name="long_name" value=""/> \
<!-- remove predefined attribute -->
        </Field>
    </Layer>
</Configuration>
"""

    csv_filename = '/vsimem/netcdf_66.csv'
    gdal.VectorTranslate(
        ofile,
        self.getTestFilePath('profile.nc'),
        format=self.driver_name,
        datasetCreationOptions=[
            'CONFIG_FILE=' + myconfig,
            'GEOMETRY_ENCODING=WKT',
        ],
    )
    gdal.VectorTranslate(
        csv_filename,
        ofile,
        format='CSV',
        layerCreationOptions=[
            'LINEFORMAT=LF',
            'GEOMETRY=AS_WKT',
            'STRING_QUOTING=IF_NEEDED',
        ],
    )

    content = gcore_util.vsi_read_file_as_string(csv_filename, max_size=10000)

    expected_content = """WKT,profile,id,my_station,foo
"POINT Z (2 49 100)",1,1,Palo Alto,bar
"POINT Z (3 50 50)",2,2,Santa Fe,baz
"POINT Z (2 49 200)",1,3,Palo Alto,baw
"POINT Z (3 50 100)",2,4,Santa Fe,baz2
"""
    self.assertEqual(content, expected_content)

    gdal.Unlink(csv_filename)

    self.assertTrue(netcdf_have_ncdump())
    hdr = netcdf_ncdump(ofile)
    self.assertIn('char my_station(obs, my_station_max_width)', hdr)
    self.assertIn('my_station:long_name = "my station attribute"', hdr)
    self.assertIn('lon:my_extra_lon_attribute = "foo"', hdr)
    self.assertNotIn('lat:long_name', hdr)
    self.assertIn('id:my_extra_attribute = 5.23', hdr)
    self.assertIn('profile:cf_role = "profile_id"', hdr)
    self.assertIn('parentIndex:instance_dimension = "profile"', hdr)
    self.assertIn(':featureType = "profile"', hdr)
    gdal.Unlink(ofile)

  # ticket #5950: optimize IReadBlock() and CheckData() handling of partial
  # blocks in the x axischeck for partial block reading.
  def test_netcdf_67(self):
    # disable bottom-up mode to use the real file's blocks size
    with gdal.config_option('GDAL_NETCDF_BOTTOMUP', 'NO'):
      # for the moment the next test using check_stat does not work, seems like
      # the last pixel (9) of the image is not handled by stats...
      # tst =
      # gdaltest.GDALTest(self.driver_name, 'partial_block_ticket5950.nc',1, 45)
      # result = tst.testOpen( check_stat=(1, 9, 5, 2.582) )
      # so for the moment compare the full image
      with gdal.Open(
          self.getTestFilePath('partial_block_ticket5950.nc'),
          gdal.GA_ReadOnly,
      ) as ds:
        ref = numpy.arange(1, 10).reshape((3, 3))
        self.assertTrue(
            numpy.array_equal(ds.GetRasterBand(1).ReadAsArray(), ref)
        )

  # Test reading SRS from srid attribute (#6613).
  def test_netcdf_68(self):
    ds = gdal.Open(self.getTestFilePath('srid.nc'))
    wkt = ds.GetProjectionRef()
    self.assertIn('6933', wkt)

  # Test opening a dataset with a 1D variable with 0 record (#6645).
  def test_netcdf_69(self):
    ds = gdal.Open(self.getTestFilePath('test6645.nc'))
    self.assertIsNotNone(ds)

  # Test that we don't erroneously identify non-longitude axis as
  # longitude (#6759).
  def test_netcdf_70(self):
    ds = gdal.Open(self.getTestFilePath('test6759.nc'))
    gt = ds.GetGeoTransform()
    expected_gt = [304250.0, 250.0, 0.0, 4952500.0, 0.0, -250.0]
    for i in range(6):
      self.assertAlmostEqual(gt[i], expected_gt[i], delta=1e-3)

  # Test that we take into account x and y offset and scaling
  # (https://github.com/OSGeo/gdal/pull/200).
  def test_netcdf_71(self):
    ds = gdal.Open(self.getTestFilePath('test_coord_scale_offset.nc'))
    gt = ds.GetGeoTransform()
    expected_gt = (
        -690769.999,
        1015.881,
        0.0,
        2040932.183,
        0.0,
        1015.881,
    )  # TODO: b/430052067 - some of these numbers differ from upstream???
    for i in range(6):
      self.assertAlmostEqual(gt[i], expected_gt[i], delta=1e-3)

  # Test int64 attributes / dim.
  def test_netcdf_72(self):
    ds = gdal.Open(self.getTestFilePath('int64dim.nc'))
    mdi = ds.GetRasterBand(1).GetMetadataItem('NETCDF_DIM_TIME')
    self.assertEqual(mdi, '123456789012')

  # Test geostationary with radian units.
  # (https://github.com/OSGeo/gdal/pull/220)
  def test_netcdf_73(self):
    ds = gdal.Open(self.getTestFilePath('geos_rad.nc'))
    gt = ds.GetGeoTransform()
    expected_gt = (
        -5979486.362104082,
        1087179.4077774752,
        0.0,
        -5979487.123448145,
        0.0,
        1087179.4077774752,
    )  # TODO: b/430052067 - some of these numbers differ from upstream???
    for i in range(6):
      self.assertAlmostEqual(gt[i], expected_gt[i], delta=1e-3)

  # test geostationary with microradian units
  # (https://github.com/OSGeo/gdal/pull/220)
  def test_netcdf_74(self):
    ds = gdal.Open(self.getTestFilePath('geos_microradian.nc'))
    gt = ds.GetGeoTransform()
    expected_gt = (
        -5739675.119757546,
        615630.8078590936,
        0.0,
        -1032263.7666924844,
        0.0,
        615630.8078590936,
    )  # TODO: b/430052067 - some of these numbers differ from upstream???
    for i in range(6):
      self.assertAlmostEqual(gt[i], expected_gt[i], delta=1e-3)

  # TODO: b/430052067 - test_netcdf_75 - ENABLE_NCDUMP not set
  # TODO: b/430052067 - test_netcdf_76 - ENABLE_NCDUMP not set

  # test opening a raster file that used to be confused with a vector file
  # (#6974)
  def test_netcdf_77(self):
    filepath = self.getTestFilePath('fake_Oa01_radiance.nc')
    ds = gdal.Open(filepath)
    subdatasets = ds.GetMetadata('SUBDATASETS')
    self.assertLen(subdatasets, 2 * 2)

    ds = gdal.Open(f'NETCDF:{filepath}:Oa01_radiance')
    self.assertFalse(ds.GetMetadata('GEOLOCATION'))

  # test we handle correctly valid_range={0,255} for a byte dataset with
  # negative nodata value
  def test_netcdf_78(self):
    filepath = self.getTestFilePath('byte_with_valid_range.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 240)
    data = ds.GetRasterBand(1).ReadRaster()
    data = struct.unpack('B' * 4, data)
    self.assertEqual(data, (128, 129, 126, 127))

  # test we handle correctly _Unsigned="true" for a byte dataset with
  # negative nodata value
  def test_netcdf_79(self):
    filepath = self.getTestFilePath(
        'byte_with_neg_fillvalue_and_unsigned_hint.nc'
    )
    ds = gdal.Open(filepath)
    self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 240)
    data = ds.GetRasterBand(1).ReadRaster()
    data = struct.unpack('B' * 4, data)
    self.assertEqual(data, (128, 129, 126, 127))

  # Test creating and opening with accent
  def test_netcdf_80(self):
    self.CheckOpen(
        gdrivers_util.GetTestFilePath('gtiff/byte.tif'), check_driver=False
    )
    # CheckCreateCopy will create a file named self.dst_file
    # We need to rename it afterwards.
    self.CheckCreateCopy(
        check_geotransform=False,
        check_projection=False,
        check_stats=False,
    )
    accented_filename = os.path.join(
        os.path.dirname(self.dst_file), 'test\xc3\xa9.nc'  # pyrefly: ignore[no-matching-overload]
    )
    os.rename(self.dst_file, accented_filename)  # pyrefly: ignore[bad-argument-type]
    with gdal.Open(accented_filename) as ds:
      self.assertIsNotNone(ds)
    os.remove(accented_filename)

  # netCDF file in rotated_pole projection
  def test_netcdf_81(self):
    filepath = self.getTestFilePath('rotated_pole.nc')
    ds = gdal.Open(filepath)

    self.assertEqual(ds.RasterXSize, 137)
    self.assertEqual(ds.RasterYSize, 108)

    projection = ds.GetProjectionRef()
    # Before PROJ 7.0.1
    deprecated_expected_projection = (
        'PROJCS["unnamed",GEOGCS["unknown",DATUM["unnamed",'
        'SPHEROID["Spheroid",6367470,594.313048347956]],'
        'PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433,'
        'AUTHORITY["EPSG","9122"]]],PROJECTION["Rotated_pole"],'
        'UNIT["metre",1,AUTHORITY["EPSG","9001"]],AXIS["Easting",EAST],'
        'AXIS["Northing",NORTH],EXTENSION["PROJ4","+proj=ob_tran '
        '+o_proj=longlat +lon_0=18 +o_lon_p=0 +o_lat_p=39.25 +a=6367470 '
        '+b=6356756 +to_meter=0.0174532925199433 +wktext"]]'
    )

    expected_projection = (
        'GEOGCRS["unnamed",BASEGEOGCRS["unknown",DATUM["unknown",'
        'ELLIPSOID["unknown",6367470,594.313048347956,LENGTHUNIT["metre",1,'
        'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
        '0.0174532925199433],ID["EPSG",8901]]],DERIVINGCONVERSION["unknown",'
        'METHOD["PROJ ob_tran o_proj=longlat"],PARAMETER["lon_0",18,'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
        'PARAMETER["o_lon_p",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["o_lat_p",39.25,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],CS[ellipsoidal,2],'
        'AXIS["longitude",east,ORDER[1],ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],AXIS["latitude",north,ORDER[2],ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]]'
    )

    newer_expected_projection = (
        'GEOGCRS["Rotated_pole",BASEGEOGCRS["unknown",DATUM["unnamed",'
        'ELLIPSOID["Spheroid",6367470,594.313048347956,LENGTHUNIT["metre",1,'
        'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],DERIVINGCONVERSION["Pole '
        'rotation (netCDF CF convention)",METHOD["Pole rotation (netCDF CF '
        'convention)"],PARAMETER["Grid north pole latitude (netCDF CF '
        'convention)",39.25,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["Grid north pole longitude (netCDF CF '
        'convention)",-162,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["North pole grid longitude (netCDF CF '
        'convention)",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]]],CS[ellipsoidal,2],AXIS["latitude",north,ORDER[1],'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
        'AXIS["longitude",east,ORDER[2],ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]]]'
    )

    self.assertIn(
        projection,
        (
            newer_expected_projection,
            expected_projection,
            deprecated_expected_projection,
        ),
    )

    gt = ds.GetGeoTransform()
    expected_gt = (-35.47, 0.44, 0.0, 23.65, 0.0, -0.44)
    for i in range(6):
      self.assertAlmostEqual(gt[i], expected_gt[i], delta=1e-3)

  # Write netCDF file in rotated_pole projection.
  def test_netcdf_write_rotated_pole_from_method_proj(self):
    tmp_path = self.create_tempdir()
    ofile = os.path.join(tmp_path.full_path, 'out.nc')
    with gdal.GetDriverByName(self.driver_name).Create(ofile, 2, 2) as ds:
      gt = [2, 1, 0, 49, 0, -1]
      ds.SetGeoTransform(gt)
      ds.SetProjection(
          'GEOGCRS["unnamed",BASEGEOGCRS["unknown",DATUM["unknown",'
          'ELLIPSOID["unknown",6367470,594.313048347956,LENGTHUNIT["metre",1,'
          'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
          '0.0174532925199433],ID["EPSG",8901]]],DERIVINGCONVERSION["unknown",'
          'METHOD["PROJ ob_tran o_proj=longlat"],PARAMETER["lon_0",18,'
          'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
          'PARAMETER["o_lon_p",0,ANGLEUNIT["degree",0.0174532925199433,'
          'ID["EPSG",9122]]],PARAMETER["o_lat_p",39.25,ANGLEUNIT["degree",'
          '0.0174532925199433,ID["EPSG",9122]]]],CS[ellipsoidal,2],'
          'AXIS["longitude",east,ORDER[1],ANGLEUNIT["degree",'
          '0.0174532925199433,ID["EPSG",9122]]],AXIS["latitude",north,'
          'ORDER[2],ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]]]'
      )

    with gdal.Open(ofile) as ds:
      got_gt = ds.GetGeoTransform()
      wkt = ds.GetProjectionRef()
      md = ds.GetMetadata()

    gdal.Unlink(ofile)

    older_wkt = (
        'GEOGCRS["unnamed",BASEGEOGCRS["unknown",DATUM["unknown",'
        'ELLIPSOID["unknown",6367470,594.313048347956,LENGTHUNIT["metre",1,'
        'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
        '0.0174532925199433],ID["EPSG",8901]]],DERIVINGCONVERSION["unknown",'
        'METHOD["PROJ ob_tran o_proj=longlat"],PARAMETER["lon_0",18,'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
        'PARAMETER["o_lon_p",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["o_lat_p",39.25,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],CS[ellipsoidal,2],'
        'AXIS["longitude",east,ORDER[1],ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]],AXIS["latitude",north,'
        'ORDER[2],ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]]]'
    )

    newer_wkt = (
        'GEOGCRS["Rotated_pole",BASEGEOGCRS["unknown",DATUM["unnamed",'
        'ELLIPSOID["Spheroid",6367470,594.313048347956,LENGTHUNIT["metre",1,'
        'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],DERIVINGCONVERSION["Pole '
        'rotation (netCDF CF convention)",METHOD["Pole rotation (netCDF CF '
        'convention)"],PARAMETER["Grid north pole latitude (netCDF CF '
        'convention)",39.25,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["Grid north pole longitude (netCDF CF '
        'convention)",-162,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["North pole grid longitude (netCDF CF '
        'convention)",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]]],CS[ellipsoidal,2],AXIS["latitude",north,ORDER[1],'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
        'AXIS["longitude",east,ORDER[2],ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]]'
    )

    deprecated_wkt = (
        'PROJCS["unnamed",GEOGCS["unknown",DATUM["unnamed",'
        'SPHEROID["Spheroid",6367470,594.313048347956]],'
        'PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433,'
        'AUTHORITY["EPSG","9122"]]],PROJECTION["Rotated_pole"],'
        'UNIT["metre",1,AUTHORITY["EPSG","9001"]],AXIS["Easting",EAST],'
        'AXIS["Northing",NORTH],EXTENSION["PROJ4","+proj=ob_tran '
        '+o_proj=longlat +lon_0=18 +o_lon_p=0 +o_lat_p=39.25 +a=6367470 '
        '+b=6356756 +to_meter=0.0174532925199433 +wktext"]]'
    )

    self.assertIn(wkt, (older_wkt, newer_wkt, deprecated_wkt))
    self.assertIterAlmostEqual(got_gt, gt, delta=1e-6)
    self.assertEqual(md['rlat#standard_name'], 'grid_latitude')
    self.assertEqual(md['rlon#standard_name'], 'grid_longitude')

  # Write netCDF file in rotated_pole projection.
  def test_netcdf_write_rotated_pole_from_method_netcdf_cf(self):
    tmp_path = self.create_tempdir()
    ofile = os.path.join(tmp_path.full_path, 'out.nc')

    older_wkt = (
        'GEOGCRS["unnamed",BASEGEOGCRS["unknown",DATUM["unknown",'
        'ELLIPSOID["unknown",6367470,594.313048347956,LENGTHUNIT["metre",1,'
        'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
        '0.0174532925199433],ID["EPSG",8901]]],DERIVINGCONVERSION["unknown",'
        'METHOD["PROJ ob_tran o_proj=longlat"],PARAMETER["lon_0",18,'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
        'PARAMETER["o_lon_p",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["o_lat_p",39.25,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],CS[ellipsoidal,2],'
        'AXIS["longitude",east,ORDER[1],ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]],AXIS["latitude",north,'
        'ORDER[2],ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]]]'
    )
    newer_wkt = (
        'GEOGCRS["Rotated_pole",BASEGEOGCRS["unknown",DATUM["unnamed",'
        'ELLIPSOID["Spheroid",6367470,594.313048347956,LENGTHUNIT["metre",1,'
        'ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],DERIVINGCONVERSION["Pole '
        'rotation (netCDF CF convention)",METHOD["Pole rotation (netCDF CF '
        'convention)"],PARAMETER["Grid north pole latitude (netCDF CF '
        'convention)",39.25,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["Grid north pole longitude (netCDF CF '
        'convention)",-162,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],PARAMETER["North pole grid longitude (netCDF CF '
        'convention)",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]]],CS[ellipsoidal,2],AXIS["latitude",north,ORDER[1],'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],'
        'AXIS["longitude",east,ORDER[2],ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]]'
    )

    deprecated_wkt = (
        'PROJCS["unnamed",GEOGCS["unknown",DATUM["unnamed",'
        'SPHEROID["Spheroid",6367470,594.313048347956]],'
        'PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433,'
        'AUTHORITY["EPSG","9122"]]],PROJECTION["Rotated_pole"],'
        'UNIT["metre",1,AUTHORITY["EPSG","9001"]],AXIS["Easting",EAST],'
        'AXIS["Northing",NORTH],EXTENSION["PROJ4","+proj=ob_tran '
        '+o_proj=longlat +lon_0=18 +o_lon_p=0 +o_lat_p=39.25 +a=6367470 '
        '+b=6356756 +to_meter=0.0174532925199433 +wktext"]]'
    )

    with gdal.GetDriverByName(self.driver_name).Create(ofile, 2, 2) as ds:
      ds.SetGeoTransform([2, 1, 0, 49, 0, -1])
      # Use the newer WKT for creation, as the method name suggests
      ds.SetProjection(newer_wkt)

    with gdal.Open(ofile) as ds:
      wkt = ds.GetProjectionRef()

    gdal.Unlink(ofile)

    self.assertIn(wkt, (older_wkt, newer_wkt, deprecated_wkt))

  # Write netCDF file in rotated_pole projection.
  def test_netcdf_write_rotated_pole_from_method_grib(self):
    tmp_path = self.create_tempdir()
    ofile = os.path.join(tmp_path.full_path, 'out.nc')

    with gdal.GetDriverByName(self.driver_name).Create(ofile, 2, 2) as ds:
      ds.SetGeoTransform([2, 1, 0, 49, 0, -1])
      ds.SetProjection(
          'GEOGCRS["Coordinate System imported from GRIB '
          'file",BASEGEOGCRS["Coordinate System imported from GRIB '
          'file",DATUM["unnamed",ELLIPSOID["Sphere",6367470,0,LENGTHUNIT['
          '"metre",1,ID["EPSG",9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT['
          '"degree",0.0174532925199433,ID["EPSG",9122]]]],DERIVINGCONVERSION['
          '"Pole rotation (GRIB convention)",METHOD["Pole rotation (GRIB '
          'convention)"],PARAMETER["Latitude of the southern pole (GRIB '
          'convention)",-30,ANGLEUNIT["degree",0.0174532925199433,'
          'ID["EPSG",9122]]],PARAMETER["Longitude of the southern pole (GRIB '
          'convention)",-15,ANGLEUNIT["degree",0.0174532925199433,'
          'ID["EPSG",9122]]],PARAMETER["Axis rotation (GRIB '
          'convention)",0,ANGLEUNIT["degree",0.0174532925199433,'
          'ID["EPSG",9122]]]],CS[ellipsoidal,2],AXIS["latitude",north,'
          'ORDER[1],ANGLEUNIT["degree",0.0174532925199433,'
          'ID["EPSG",9122]]],AXIS["longitude",east,ORDER[2],ANGLEUNIT["degree",'
          '0.0174532925199433,ID["EPSG",9122]]]]'
      )

    with gdal.Open(ofile) as ds:
      wkt = ds.GetProjectionRef()

    gdal.Unlink(ofile)

    # Before PROJ 7.0.1
    deprecated_expected_projection = (
        'PROJCS["unnamed",GEOGCS["unknown",DATUM["unnamed",SPHEROID["Spheroid",'
        '6367470,0]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433,'
        'AUTHORITY["EPSG","9122"]]],PROJECTION["Rotated_pole"],UNIT["metre",'
        '1,AUTHORITY["EPSG","9001"]],AXIS["Easting",EAST],AXIS["Northing",'
        'NORTH],EXTENSION["PROJ4","+proj=ob_tran +o_proj=longlat +lon_0=-15 '
        '+o_lon_p=0 +o_lat_p=30 +a=6367470 +b=6367470 +to_meter='
        '0.0174532925199433 +wktext"]]'
    )

    older_wkt = (
        'GEOGCRS["unnamed",BASEGEOGCRS["unknown",DATUM["unknown",ELLIPSOID['
        '"unknown",6367470,0,LENGTHUNIT["metre",1,ID["EPSG",9001]]]],PRIMEM'
        '["Greenwich",0,ANGLEUNIT["degree",0.0174532925199433],ID["EPSG",'
        '8901]]],DERIVINGCONVERSION["unknown",METHOD["PROJ ob_tran '
        'o_proj=longlat"],PARAMETER["lon_0",-15,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]],PARAMETER["o_lon_p",0,'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],PARAMETER'
        '["o_lat_p",30,ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",'
        '9122]]]],CS[ellipsoidal,2],AXIS["longitude",east,ORDER[1],ANGLEUNIT'
        '["degree",0.0174532925199433,ID["EPSG",9122]]],AXIS["latitude",'
        'north,ORDER[2],ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",'
        '9122]]]]'
    )

    newer_wkt = (
        'GEOGCRS["Rotated_pole",BASEGEOGCRS["unknown",DATUM["unnamed",'
        'ELLIPSOID["Spheroid",6367470,0,LENGTHUNIT["metre",1,ID["EPSG",'
        '9001]]]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]]],DERIVINGCONVERSION["Pole rotation (netCDF CF '
        'convention)",METHOD["Pole rotation (netCDF CF convention)"],'
        'PARAMETER["Grid north pole latitude (netCDF CF convention)",30,'
        'ANGLEUNIT["degree",0.0174532925199433,ID["EPSG",9122]]],PARAMETER'
        '["Grid north pole longitude (netCDF CF convention)",-195,ANGLEUNIT'
        '["degree",0.0174532925199433,ID["EPSG",9122]]],PARAMETER["North pole '
        'grid longitude (netCDF CF convention)",0,ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]],CS[ellipsoidal,2],'
        'AXIS["latitude",north,ORDER[1],ANGLEUNIT["degree",0.0174532925199433,'
        'ID["EPSG",9122]]],AXIS["longitude",east,ORDER[2],ANGLEUNIT["degree",'
        '0.0174532925199433,ID["EPSG",9122]]]]'
    )

    self.assertIn(wkt, (deprecated_expected_projection, older_wkt, newer_wkt))

  # netCDF file with extra dimensions that are oddly indexed (1D variable
  # 1D variable, several corresponding variables)
  def test_netcdf_82(self):
    filepath = self.getTestFilePath('oddly_indexed_extra_dims.nc')
    with gdal.quiet_errors():
      ds = gdal.Open(filepath)
    md = ds.GetMetadata()
    expected_md = {
        'NETCDF_DIM_extra_dim_with_var_of_different_name_VALUES': '{100,200}',
        'NETCDF_DIM_EXTRA': (
            '{extra_dim_with_several_variables,extra_dim_without_variable,'
            'extra_dim_with_var_of_different_name}'
        ),
        'x#standard_name': 'projection_x_coordinate',
        'NC_GLOBAL#Conventions': 'CF-1.5',
        'y#standard_name': 'projection_y_coordinate',
        'NETCDF_DIM_extra_dim_with_var_of_different_name_DEF': '{2,6}',
    }
    self.assertEqual(md, expected_md)

    md = ds.GetRasterBand(1).GetMetadata()
    expected_md = {
        'NETCDF_DIM_extra_dim_with_several_variables': '1',
        'NETCDF_DIM_extra_dim_with_var_of_different_name': '100',
        'NETCDF_DIM_extra_dim_without_variable': '1',
        'NETCDF_VARNAME': 'data',
    }
    self.assertEqual(md, expected_md)

  # Test complex data subsets
  def test_netcdf_83(self):
    filepath = self.getTestFilePath('complex.nc')
    ds = gdal.Open(filepath)
    sds_list = ds.GetMetadata('SUBDATASETS')

    self.assertLen(sds_list, 6)

    self.assertEqual(sds_list['SUBDATASET_1_NAME'], f'NETCDF:"{filepath}":f32')
    self.assertEqual(sds_list['SUBDATASET_2_NAME'], f'NETCDF:"{filepath}":f64')
    self.assertEqual(
        sds_list['SUBDATASET_3_NAME'], f'NETCDF:"{filepath}":/group/fmul'
    )

  # Confirm complex subset data access and checksum
  # Start with Float32
  def test_netcdf_84(self):
    filepath = self.getTestFilePath('complex.nc')
    self.CheckOpen(f'NETCDF:"{filepath}":f32')
    self.assertEqual(self.src.GetRasterBand(1).DataType, gdal.GDT_CFloat32)  # pyrefly: ignore[missing-attribute]
    self.CheckBand(1, 465)

  # Repeat for Float64
  def test_netcdf_85(self):
    filepath = self.getTestFilePath('complex.nc')
    self.CheckOpen(f'NETCDF:"{filepath}":f64')
    self.assertEqual(self.src.GetRasterBand(1).DataType, gdal.GDT_CFloat64)  # pyrefly: ignore[missing-attribute]
    self.CheckBand(1, 546)

  # Check for groups support
  def test_netcdf_86(self):
    filepath = self.getTestFilePath('complex.nc')
    self.CheckOpen(f'NETCDF:"{filepath}":/group/fmul')
    self.assertEqual(self.src.GetRasterBand(1).DataType, gdal.GDT_CFloat32)  # pyrefly: ignore[missing-attribute]

    self.CheckBand(1, 453)
    self.CheckBand(2, 629)
    self.CheckBand(3, 473)

  # TODO: b/430052067 - test_netcdf_uffd

  # netCDF file containing both rasters and vectors
  def test_netcdf_mixed_raster_vector(self):
    filepath = self.getTestFilePath('nc_mixed_raster_vector.nc')
    ds = gdal.Open(f'NETCDF:{filepath}:Band1')
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

    ds = ogr.Open(filepath)
    lyr = ds.GetLayer(0)
    f = lyr.GetNextFeature()
    self.assertEqual(f['PRFEDEA'], '35043411')

  # Test opening a file with an empty double attribute
  # https://github.com/OSGeo/gdal/issues/1303
  def test_netcdf_open_empty_double_attr(self):
    filepath = self.getTestFilePath('empty_double_attr.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

  # Test writing and reading a file with huge block size
  # This requires a lot of memory when running in MSAN mode.
  def test_netcdf_huge_block_size(self):
    if sys.maxsize < 2**32:
      self.skipTest('Test not available on 32 bit')

    if psutil.virtual_memory().available < 2 * 50000 * 50000:
      self.skipTest('Not enough virtual memory available')

    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')

    with gdal.config_option('GDAL_CACHEMAX', str(50000 * 50000 + 100000)):
      with gdal.config_option('BLOCKYSIZE', '50000'):
        gdal.Translate(
            tmpfilename,
            gdrivers_util.GetTestFilePath('../../gcore/testdata/byte.tif'),
            options=(
                '-f netCDF -outsize 50000 50000 -co WRITE_BOTTOMUP=NO'
                ' -co COMPRESS=DEFLATE -co FORMAT=NC4'
            ),
        )

    ds = gdal.Open(tmpfilename)
    self.assertIsNotNone(ds)
    data = ds.ReadRaster(
        0, 0, ds.RasterXSize, ds.RasterYSize, buf_xsize=20, buf_ysize=20
    )
    self.assertTrue(data)
    ref_ds = gdal.Open(
        gdrivers_util.GetTestFilePath('../../gcore/testdata/byte.tif')
    )
    self.assertEqual(data, ref_ds.ReadRaster())

  # Test reading a netCDF file whose fastest varying dimension is Latitude, and
  # slowest one is Longitude
  # https://lists.osgeo.org/pipermail/gdal-dev/2019-March/049931.html
  # Currently we expose it in a 'raw' way, but make sure that geotransform and
  # geoloc arrays reflect the georeferencing correctly
  def test_netcdf_swapped_x_y_dimension(self):
    filepath = self.getTestFilePath('swapedxy.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(ds.RasterXSize, 4)
    self.assertEqual(ds.RasterYSize, 8)
    self.assertEqual(ds.GetGeoTransform(), (90.0, -45.0, 0, -180, 0.0, 45.0))
    data = ds.GetRasterBand(1).ReadRaster()
    data = struct.unpack('h' * 4 * 8, data)
    self.assertEqual(data, tuple(range(32)))
    md = ds.GetMetadata('GEOLOCATION')
    expected_md = {
        'LINE_OFFSET': '0',
        'X_DATASET': f'NETCDF:"{filepath}":Latitude',
        'SWAP_XY': 'YES',
        'PIXEL_STEP': '1',
        'SRS': (
            'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,'
            '298.257223563,AUTHORITY["EPSG","7030"]],AUTHORITY["EPSG",'
            '"6326"]],PRIMEM["Greenwich",0,AUTHORITY["EPSG","8901"]],UNIT['
            '"degree",0.0174532925199433,AUTHORITY["EPSG","9122"]],'
            'AXIS["Latitude",NORTH],AXIS["Longitude",EAST],'
            'AUTHORITY["EPSG","4326"]]'
        ),
        'PIXEL_OFFSET': '0',
        'X_BAND': '1',
        'LINE_STEP': '1',
        'Y_DATASET': f'NETCDF:"{filepath}":Longitude',
        'Y_BAND': '1',
        'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
    }
    self.assertEqual(md, expected_md, md)

    ds = gdal.Open(md['X_DATASET'])
    self.assertEqual(ds.RasterXSize, 4)
    self.assertEqual(ds.RasterYSize, 1)
    data = ds.GetRasterBand(1).ReadRaster()
    data = struct.unpack('f' * 4, data)
    self.assertEqual(data, (67.5, 22.5, -22.5, -67.5))

    ds = gdal.Open(md['Y_DATASET'])
    self.assertEqual(ds.RasterXSize, 8)
    self.assertEqual(ds.RasterYSize, 1)
    data = ds.GetRasterBand(1).ReadRaster()
    data = struct.unpack('f' * 8, data)
    self.assertEqual(
        data, (-157.5, -112.5, -67.5, -22.5, 22.5, 67.5, 112.5, 157.5)
    )

    ds = gdal.Warp('', filepath, options='-f MEM -geoloc -ts 8 4')
    self.assertEqual(ds.RasterXSize, 8)
    self.assertEqual(ds.RasterYSize, 4)
    self.assertIterAlmostEqual(
        ds.GetGeoTransform(), (-180.0, 45.0, 0.0, 90, 0.0, -45.0)
    )
    data = ds.GetRasterBand(1).ReadRaster()
    data = struct.unpack('h' * 8 * 4, data)
    # transposed array
    expected_data = (
        0,
        4,
        8,
        12,
        16,
        20,
        24,
        28,
        1,
        5,
        9,
        13,
        17,
        21,
        25,
        29,
        2,
        6,
        10,
        14,
        18,
        22,
        26,
        30,
        3,
        7,
        11,
        15,
        19,
        23,
        27,
        31,
    )
    self.assertEqual(data, expected_data)

  # Test reading a netCDF file whose grid_mapping attribute uses an
  # expanded form
  def test_netcdf_expanded_form_of_grid_mapping(self):
    filepath = self.getTestFilePath('expanded_form_of_grid_mapping.nc')
    ds = gdal.Open(filepath)
    wkt = ds.GetProjectionRef()
    self.assertIn('Transverse_Mercator', wkt)

  # basic file creation tests

  # Some tests we don't need to do for each type.
  @parameterized.named_parameters(
      ('SetGeoTransform', 'CheckSetGeoTransform'),
      ('SetProjection', 'CheckSetProjection'),
      # SetMetadata() not supported
      # ('SetMetadata', 'CheckSetMetadata'),
  )
  def test_netcdf_functions_1(self, testfunction):
    filepath = gdrivers_util.GetTestFilePath('gtiff/byte.tif')
    self.CheckOpen(filepath, check_driver=False)
    getattr(self, testfunction)()

  # (filename, checksum) tuples for the parameterized tests below.
  init_list = [
      ('gtiff/byte.tif', 4672),
      ('gtiff/int8.tif', 1046),
      ('gtiff/int16.tif', 4672),
      ('gtiff/int32.tif', 4672),
      ('gtiff/float32.tif', 4672),
      ('gtiff/float64.tif', 4672),
  ]

  # Others we do for each pixel type.
  @parameterized.named_parameters(
      [(tup[0].split('.')[0],) + tup for tup in init_list]
  )
  def test_netcdf_functions_2_create_copy(self, filename, checksum):
    filepath = gdrivers_util.GetTestFilePath(filename)
    self.CheckOpen(filepath, check_driver=False)
    self.CheckBand(1, checksum)
    self.CheckCreateCopy()

  @parameterized.named_parameters(
      [(tup[0].split('.')[0],) + tup for tup in init_list]
  )
  def test_netcdf_functions_2_create(self, filename, checksum):
    filepath = gdrivers_util.GetTestFilePath(filename)
    self.CheckOpen(filepath, check_driver=False)
    self.CheckBand(1, checksum)
    self.CheckCreate()

  @parameterized.named_parameters(
      [(tup[0].split('.')[0],) + tup for tup in init_list]
  )
  def test_netcdf_functions_2_set_nodata(self, filename, checksum):
    filepath = gdrivers_util.GetTestFilePath(filename)
    self.CheckOpen(filepath, check_driver=False)
    self.CheckBand(1, checksum)
    self.CheckSetNoDataValue()

  #  simple geometry tests

  #  basic tests
  def test_bad_cf1_8(self):
    # basic resilience test, make sure it can exit "gracefully"
    # if not it will abort all tests
    with gdal.quiet_errors():
      bad_geometry = ogr.Open(
          gdrivers_util.GetTestFilePath('netcdf-sg/no_geometry_type.nc')
      )
      bad_feature = ogr.Open(
          gdrivers_util.GetTestFilePath('netcdf-sg/bad_feature_test.nc')
      )
      missing_node_counts_test = ogr.Open(
          gdrivers_util.GetTestFilePath('netcdf-sg/missing_node_counts_test.nc')
      )
      uneq_x_y = ogr.Open(
          gdrivers_util.GetTestFilePath('netcdf-sg/unequal_xy.nc')
      )
      corrupt_poly_1 = ogr.Open(
          gdrivers_util.GetTestFilePath(
              'netcdf-sg/corrupted_polygon_ncpncir.nc'
          )
      )
      corrupt_poly_2 = ogr.Open(
          gdrivers_util.GetTestFilePath('netcdf-sg/corrupted_polygon_pnc.nc')
      )
      corrupt_poly_3 = ogr.Open(
          gdrivers_util.GetTestFilePath('netcdf-sg/corrupted_polygon_ir.nc')
      )

    # error IS fatal
    self.assertIsNone(bad_geometry)
    self.assertIsNone(bad_feature)
    self.assertIsNone(missing_node_counts_test)
    self.assertIsNone(corrupt_poly_1)
    self.assertIsNone(corrupt_poly_2)
    self.assertIsNone(corrupt_poly_3)
    self.assertIsNone(uneq_x_y)

  def test_point_read(self):
    singleton_pt = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/point_test.nc')
    )

    lc = singleton_pt.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = singleton_pt.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    # Test each geometry directly
    expected_wkts = [
        'POINT (1 -1)',
        'POINT (2 -2)',
        'POINT (3 -3)',
        'POINT (4 -4)',
        'POINT (5 -5)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_point3D_read(self):
    singleton_pt = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/point3D_test.nc')
    )

    lc = singleton_pt.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = singleton_pt.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    # Test each geometry directly
    expected_wkts = [
        'POINT (1 -1 1)',
        'POINT (2 -2 -2)',
        'POINT (3 -3 3)',
        'POINT (4 -4 -4)',
        'POINT (5 -5 5)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multipoint_read(self):
    multipoints = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multipoint_test.nc')
    )
    self.assertIsNotNone(multipoints)

    lc = multipoints.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = multipoints.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTIPOINT (1 -1,2 -2,3 -3,4 -4)',
        'MULTIPOINT (5 -5,6 -6,7 -7,8 -8)',
        'MULTIPOINT (9 -9,10 -10,-1 1,-2 2)',
        'MULTIPOINT (-3 3,-4 4,-5 5,-6 6)',
        'MULTIPOINT (-7 7,-8 8,-9 9,-10 10)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multipoint3D_read(self):
    multipoints = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multipoint3D_test.nc')
    )
    self.assertIsNotNone(multipoints)

    lc = multipoints.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = multipoints.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTIPOINT (1 -1 1,2 -2 -2,3 -3 3,4 -4 -4)',
        'MULTIPOINT (5 -5 5,6 -6 -6,7 -7 7,8 -8 -8)',
        'MULTIPOINT (9 -9 9,10 -10 -10,-1 1 -1,-2 2 2)',
        'MULTIPOINT (-3 3 -3,-4 4 4,-5 5 -5,-6 6 6)',
        'MULTIPOINT (-7 7 -7,-8 8 8,-9 9 -9,-10 10 10)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_line_read(self):
    line = ogr.Open(gdrivers_util.GetTestFilePath('netcdf-sg/line_test.nc'))
    self.assertIsNotNone(line)

    lc = line.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = line.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'LINESTRING (1 -1,2 -2,3 -3,4 -4)',
        'LINESTRING (5 -5,6 -6,7 -7,8 -8)',
        'LINESTRING (9 -9,10 -10,-1 1,-2 2)',
        'LINESTRING (-3 3,-4 4,-5 5,-6 6)',
        'LINESTRING (-7 7,-8 8,-9 9,-10 10)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_line3D_read(self):
    line = ogr.Open(gdrivers_util.GetTestFilePath('netcdf-sg/line3D_test.nc'))
    self.assertIsNotNone(line)

    lc = line.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = line.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'LINESTRING (1 -1 1,2 -2 -2,3 -3 3,4 -4 -4)',
        'LINESTRING (5 -5 5,6 -6 -6,7 -7 7,8 -8 -8)',
        'LINESTRING (9 -9 9,10 -10 -10,-1 1 1,-2 2 -2)',
        'LINESTRING (-3 3 3,-4 4 -4,-5 5 5,-6 6 -6)',
        'LINESTRING (-7 7 7,-8 8 -8,-9 9 9,-10 10 -10)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multiline_read(self):
    multiline = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multiline_test.nc')
    )
    self.assertIsNotNone(multiline)

    lc = multiline.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = multiline.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTILINESTRING ((1 -1),(2 -2,3 -3,4 -4))',
        'MULTILINESTRING ((5 -5,6 -6,7 -7,8 -8))',
        'MULTILINESTRING ((9 -9,10 -10,-1 1),(-2 2))',
        'MULTILINESTRING ((-3 3,-4 4),(-5 5,-6 6))',
        'MULTILINESTRING ((-7 7,-8 8,-9 9,-10 10))',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multiline3D_read(self):
    multiline = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multiline3D_test.nc')
    )
    self.assertIsNotNone(multiline)

    lc = multiline.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = multiline.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTILINESTRING ((1 -1 -1),(2 -2 2,3 -3 -3,4 -4 4))',
        'MULTILINESTRING ((5 -5 -5,6 -6 6,7 -7 -7,8 -8 8))',
        'MULTILINESTRING ((9 -9 -9,10 -10 10,-1 1 -1),(-2 2 2))',
        'MULTILINESTRING ((-3 3 -3,-4 4 4),(-5 5 -5,-6 6 6))',
        'MULTILINESTRING ((-7 7 -7,-8 8 8,-9 9 -9,-10 10 10))',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_polygon_read(self):
    polygon = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/polygon_test.nc')
    )
    self.assertIsNotNone(polygon)

    lc = polygon.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = polygon.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'POLYGON ((0 0,1 0,1 1,0 0))',
        'POLYGON ((3 0,4 0,4 1,3 1,3 0))',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_polygon3D_read(self):
    polygon = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/polygon3D_test.nc')
    )
    self.assertIsNotNone(polygon)

    lc = polygon.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = polygon.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'POLYGON ((0 0 1,1 0 2,1 1 2,0 0 1))',
        'POLYGON ((3 0 1,4 0 1,4 1 1,3 1 1,3 0 1))',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multipolygon_read(self):
    multipolygon = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multipolygon_test.nc')
    )
    self.assertIsNotNone(multipolygon)

    lc = multipolygon.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = multipolygon.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
        'MULTIPOLYGON (((3 0,4 0,4 1,3 0)),((3 0,4 1,3 1,3 0)))',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multipolygon3D_read(self):
    multipolygon = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multipolygon3D_test.nc')
    )
    self.assertIsNotNone(multipolygon)

    lc = multipolygon.GetLayerCount()
    self.assertEqual(lc, 1)
    layer = multipolygon.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTIPOLYGON (((0 0 0,1 0 5,1 1 5,0 0 0)))',
        (
            'MULTIPOLYGON (((3 0 5,4 0 10,4 1 10,3 0 5)),((3 0 10,4 1 15,3 1'
            ' 15,3 0 10)))'
        ),
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_serpenski_two_ring(self):
    s = ogr.Open(gdrivers_util.GetTestFilePath('netcdf-sg/serpenski_2nd.nc'))

    self.assertIsNotNone(s)

    lc = s.GetLayerCount()
    self.assertEqual(lc, 1)
    good_layer = s.GetLayerByName('serpenski')
    self.assertIsNotNone(good_layer)  # real layer

    self.assertEqual(good_layer.GetFeatureCount(), 1)
    self.assertEqual(good_layer.GetGeomType(), ogr.wkbMultiPolygon)

    serpenski = good_layer.GetNextFeature()
    triangle = serpenski.GetGeometryRef()
    st_wkt = triangle.ExportToWkt()

    self.assertEqual(
        st_wkt,
        'MULTIPOLYGON (((0 0,1 0,0.5 0.866025403784439,0 0),'
        '(0.5 0.0,0.75 0.433012701892219,0.25 0.433012701892219,0.5 0.0)))',
    )

  def test_serpenski3D_two_ring(self):
    s = ogr.Open(gdrivers_util.GetTestFilePath('netcdf-sg/serpenski3D_2nd.nc'))

    self.assertIsNotNone(s)

    lc = s.GetLayerCount()
    self.assertEqual(lc, 1)
    good_layer = s.GetLayerByName('serpenski')
    self.assertIsNotNone(good_layer)  # real layer

    self.assertEqual(good_layer.GetFeatureCount(), 1)
    self.assertEqual(good_layer.GetGeomType(), ogr.wkbMultiPolygon25D)

    serpenski = good_layer.GetNextFeature()
    triangle = serpenski.GetGeometryRef()
    st_wkt = triangle.ExportToWkt()

    self.assertEqual(
        st_wkt,
        'MULTIPOLYGON (((0 0 1,1 0 1,0.5 0.866025403784439 1,0 0 1),(0.5 0.0 1,'
        '0.75 0.433012701892219 1,0.25 0.433012701892219 1,0.5 0.0 1)))',
    )

  def test_flipped_axis(self):
    # similar to simple polygon test, but with flipped axis

    polygon = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/flipped_axes_test.nc')
    )
    self.assertIsNotNone(polygon)

    layer = polygon.GetLayerByName('names_geometry')

    ft = layer.GetNextFeature()
    ft_geo = ft.GetGeometryRef()
    ft_wkt = ft_geo.ExportToWkt()
    self.assertEqual(ft_wkt, 'POLYGON ((0 0,1 0,1 1,0 0))')

  def test_arbitrary_3Daxis_order(self):
    polygon = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/arbitrary_axis_order_test.nc')
    )
    self.assertIsNotNone(polygon)

    layer = polygon.GetLayerByName('names_geometry')

    ft = layer.GetNextFeature()
    ft_geo = ft.GetGeometryRef()
    ft_wkt = ft_geo.ExportToWkt()
    self.assertEqual(ft_wkt, 'POLYGON ((0 0 1,1 0 2,1 1 2,0 0 1))')

    ft = layer.GetNextFeature()
    ft_geo = ft.GetGeometryRef()
    ft_wkt = ft_geo.ExportToWkt()
    self.assertEqual(ft_wkt, 'POLYGON ((3 0 1,4 0 1,4 1 1,3 1 1,3 0 1))')

  def test_multiple_layers_one_nc(self):
    # tests whether or not an NC with multiple geometry containers can be read
    # each geometry container a layer

    s = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/multiple_containers.nc')
    )

    lc = s.GetLayerCount()
    self.assertEqual(lc, 2)
    s_triangle = s.GetLayerByName('serpenski')
    s_outline = s.GetLayerByName('serpenski_outline')

    self.assertIsNotNone(s_triangle)
    self.assertIsNotNone(s_outline)

    triangle_ft = s_triangle.GetNextFeature()
    triangle = triangle_ft.GetGeometryRef()
    self.assertEqual(triangle.GetGeometryType(), ogr.wkbMultiPolygon)
    st_wkt = triangle.ExportToWkt()
    self.assertEqual(
        st_wkt,
        'MULTIPOLYGON (((0 0,1 0,0.5 0.866025403784439,0 0),(0.5 0.0,'
        '0.75 0.433012701892219,0.25 0.433012701892219,0.5 0.0)))',
    )

    outline_ft = s_outline.GetNextFeature()
    outline = outline_ft.GetGeometryRef()
    self.assertEqual(outline.GetGeometryType(), ogr.wkbMultiLineString)
    so_wkt = outline.ExportToWkt()
    self.assertEqual(
        so_wkt,
        'MULTILINESTRING ((0 0,1 0,0.5 0.866025403784439,0 0),(0.5 0.0,'
        '0.75 0.433012701892219,0.25 0.433012701892219,0.5 0.0))',
    )

  #  advanced tests

  def test_yahara(self):
    yahara = ogr.Open(gdrivers_util.GetTestFilePath('netcdf-sg/Yahara_alb.nc'))
    self.assertIsNotNone(yahara)

    y_layer = yahara.GetLayerByName('geometry_container')
    self.assertIsNotNone(y_layer)

    # Assert some basic properties
    self.assertEqual(y_layer.GetFeatureCount(), 71)
    self.assertEqual(y_layer.GetGeomType(), ogr.wkbMultiPolygon)

    # Test getting a single feature through iteration
    first = y_layer.GetNextFeature()

    # Check fields are set correctly
    self.assertEqual(first.GetFieldAsInteger('ID'), 1)
    self.assertEqual(first.GetFieldAsInteger('GRIDCODE'), 55)
    self.assertAlmostEqual(first.GetFieldAsDouble('X_COORD'), 577251.43302)
    self.assertAlmostEqual(first.GetFieldAsDouble('Y_COORD'), 319799.04918)

    # Check spatial ref is set correctly
    f_srs = y_layer.GetSpatialRef()
    self.assertIsNotNone(f_srs)
    self.assertEqual(
        f_srs.ExportToWkt(),
        'PROJCS["unnamed",GEOGCS["unknown",DATUM["unnamed",SPHEROID["Spheroid",'
        '6378137,298.257223563]],PRIMEM["Greenwich",0],UNIT["degree",'
        '0.0174532925199433,AUTHORITY["EPSG","9122"]]],PROJECTION['
        '"Albers_Conic_Equal_Area"],PARAMETER["latitude_of_center",23],'
        'PARAMETER["longitude_of_center",-96],PARAMETER["standard_parallel_1",'
        '29.5],PARAMETER["standard_parallel_2",45.5],PARAMETER["false_easting",'
        '0],PARAMETER["false_northing",0],UNIT["metre",1,AUTHORITY["EPSG",'
        '"9001"]],AXIS["Easting",EAST],AXIS["Northing",NORTH]]',
    )

  def test_states_full_layer(self):
    states = ogr.Open(
        gdrivers_util.GetTestFilePath('netcdf-sg/cf1.8_states.nc')
    )
    self.assertIsNotNone(states)

    s_layer = states.GetLayerByName('geometry_container')
    self.assertIsNotNone(s_layer)

    # Assert some basic properties (again)
    self.assertEqual(s_layer.GetFeatureCount(), 49)
    self.assertEqual(s_layer.GetGeomType(), ogr.wkbMultiPolygon)

    # Test getting two features
    first = s_layer.GetNextFeature()
    second = s_layer.GetNextFeature()

    # try resetting and then trying again
    s_layer.ResetReading()

    first_2 = s_layer.GetNextFeature()

    # Did reset work correctly?
    self.assertTrue(first.Equal(first_2))

    # Sanity check
    self.assertFalse(first.Equal(second))

    # Check fields are set correctly
    self.assertEqual(second.GetFieldAsString('STATE_NAME'), 'Montana')
    self.assertEqual(second.GetFieldAsInteger('DRAWSEQ'), 3)
    self.assertEqual(second.GetFieldAsString('STATE_FIPS'), '30')
    self.assertEqual(second.GetFieldAsString('STATE_ABBR'), 'MT')

  #  simple geometry writing tests

  def test_point_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/point_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)
    self.assertEqual(nc_tsrc.GetLayerCount(), 1)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('point_collection')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 4)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (0.5 -0.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot1')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 -1)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot2')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1.5 -1.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot3')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 -2)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot4')

  def test_point3D_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/point3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)
    self.assertEqual(nc_tsrc.GetLayerCount(), 1)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('point_collection')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 4)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'POINT (0.5 -0.5 -1.5)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot1')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 -1 -0.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'POINT (1.5 -1.5 0.5)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot3')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 -2 1.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot4')

  def test_line_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/line_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('segv')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'LINESTRING (1.5 -1.5)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'seg1')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'LINESTRING (30.5 30.5,5 5)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'seg2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'LINESTRING (9 -9,10 -10,-1 1)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'seg3')

  def test_line3D_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/line3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('path')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'LINESTRING (0.1 0.2 0.3,99 -99 0)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'path1')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'LINESTRING (100 101 102,25 27 29)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'path2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'LINESTRING (7 -11 -7,-11 7 11,-6 1945 1918)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'path3')

  def test_polygon_no_ir_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/polygon_no_ir_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('noir_write')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'POLYGON ((0 0,1 0,1 1,0 0))'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'POLYGON ((3 0,4 0,4 1,3 1,3 0))'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Square')

  def test_polygon_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/polygon_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('shapes')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 1,3 0),'
        '(3.5 0.25,3.75 0.25,3.75 0.5,3.5 0.5,3.5 0.25)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Square_in_Square')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,-1 0,-1 -1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle_Flipped')

  def test_polygon3D_no_ir_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/polygon3D_no_ir_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('noir_write')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POLYGON ((0 0 0,1 0 2,1 1 0,0 0 2))',
    )
    self.assertEqual(feat.GetFieldAsInteger('ID'), 0)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POLYGON ((3 0 -1,4 0 -2,4 1 0,3 1 -2,3 0 -1))',
    )
    self.assertEqual(feat.GetFieldAsInteger('ID'), 1)

  def test_polygon3D_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/polygon3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('shapes')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0 0,1 0 -1,1 1 -2,0 0 -3)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Trianglything')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0 0,4 0 0,4 1 1,3 1 1,3 0 0),'
        '(3.5 0.25 1,3.75 0.25 1,3.75 0.5 1,3.5 0.5 1,3.5 0.25 1)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Prismthing')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0 0,-1 0 1,-1 -1 2,0 0 3)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Trianglyflipped')

  def test_multipoint_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipoint_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('peak_list')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'MULTIPOINT (1 -1,2 -2,4 -4)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Peaks1')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'MULTIPOINT (5 -5,6 -6,8 -8)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Peaks2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'MULTIPOINT (9 -9,10 -10,-2 2)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Peaks3')

  def test_multipoint3D_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipoint3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('drilling_sites')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'MULTIPOINT (0 -1 -5,2 -2 2)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'site1')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(), 'MULTIPOINT (7 -2 1,4 3 2,8 -8 3)'
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'site2')

  def test_multiline_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multiline_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('streams')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTILINESTRING ((1 -5),(2 -4,3 -3,4 -2,5 -1))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'fresh_river')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTILINESTRING ((-2 5,-3 4,-4 3,-5 2))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'not_so_fresh_river')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTILINESTRING ((0 1,1 0),(2 0,-2 0))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'not_fresh_river')

  def test_multiline3D_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multiline3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('streams')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTILINESTRING ((1 -5 10),(2 -4 9,3 -3 8,4 -2 7,5 -1 8))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'fresh_river')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTILINESTRING ((0 1 1,1 0 2),(2 0 1,-2 0 1))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'not_fresh_river')

  def test_multipolygon_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipolygon_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('shapes')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)),((0 0,-1 0,-1 -1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangles')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 1,3 0),(3.5 0.25,3.75 0.25,3.75 0.5,'
        '3.5 0.5,3.5 0.25)),((4 4,4 5,5 4,4 4)))',
    )
    self.assertEqual(
        feat.GetFieldAsString('NAMES'),
        'Square_in_Square_and_Triangle',
    )

  def test_multipolygon3D_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipolygon3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('shapes')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0 0,1 0 1,1 1 1,0 0 0)),'
        '((0 0 0,-1 0 -1,-1 -1 -1,0 0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Trianglies')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0 0,4 0 0,4 1 1,3 1 1,3 0 0),(3.5 0.25 0,'
        '3.75 0.25 0,3.75 0.5 0.1,3.5 0.5 0.1,3.5 0.25 0)),'
        '((4 4 100,4 5 101,5 4 101,4 4 100)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Prismy_and_Triangly')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((-2 0 -5,-2 1 -6,-1 1 -6,-2 0 -5)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Single_Triangly')

  def test_multipolygon_with_no_ir_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipolygon_no_ir_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('mpoly_shape')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 0)),((3 0,4 1,3 1,3 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'DoubleTriangle')

  def test_multipolygon3D_with_no_ir_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipolygon3D_no_ir_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('mpoly_shape')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0 0,1 0 1,1 1 2,0 0 3)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0 0,4 0 1,4 1 2,3 0 3)),'
        '((3 0 -1,4 1 -2,3 1 -3,3 0 -4)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'DoubleTriangle')

  def test_write_buffer_restrict_correctness(self):
    # Tests whether or not having the write buffer restriction
    # Writes correct data.
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath('netcdf-sg/write-tests/Yahara_alb.json')
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        src,
        format=self.driver_name,
        layerCreationOptions=['BUFFER_SIZE=4096'],
    )

    ofile2 = self.create_tempfile('out2.nc').full_path
    gdal.VectorTranslate(ofile2, src, format=self.driver_name)

    fk_ds = ogr.Open(ofile)
    db_ds = ogr.Open(ofile2)

    fk_ds_layer = fk_ds.GetLayerByName('geometry_container')
    db_ds_layer = db_ds.GetLayerByName('geometry_container')
    self.assertIsNotNone(fk_ds_layer)
    self.assertIsNotNone(db_ds_layer)

    for _ in range(71):
      lft = fk_ds_layer.GetNextFeature()
      dft = db_ds_layer.GetNextFeature()
      lftgeo = lft.GetGeometryRef()
      dftgeo = dft.GetGeometryRef()
      self.assertTrue(lftgeo.Equal(dftgeo))

  def test_write_nc_from_nc(self):
    # Tests writing a netCDF file (of different name than source) out
    # from another netCDF source file
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath('netcdf-sg/multipoint_test.nc'),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    layer = nc_tsrc.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)

    expected_wkts = [
        'MULTIPOINT (1 -1,2 -2,3 -3,4 -4)',
        'MULTIPOINT (5 -5,6 -6,7 -7,8 -8)',
        'MULTIPOINT (9 -9,10 -10,-1 1,-2 2)',
        'MULTIPOINT (-3 3,-4 4,-5 5,-6 6)',
        'MULTIPOINT (-7 7,-8 8,-9 9,-10 10)',
    ]
    for expected_wkt in expected_wkts:
      ft = layer.GetNextFeature()
      self.assertIsNotNone(ft)
      ft_geo = ft.GetGeometryRef()
      self.assertIsNotNone(ft_geo)
      ft_wkt = ft_geo.ExportToWkt()
      self.assertEqual(ft_wkt, expected_wkt)

  def test_multipolygon_with_no_ir_NC4_write(self):
    # Almost identical to test_multipolygon_with_no_ir
    # except this time, it is writing an NC4 file

    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipolygon_no_ir_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        src,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4'],
    )

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('mpoly_shape')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 0)),((3 0,4 1,3 1,3 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'DoubleTriangle')

  def test_multipolygon3D_NC4C_write(self):
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/multipolygon3D_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    # This test is identical to test_multipolygon3D_write
    # except it writes to NC4C

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        src,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4C'],
    )

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('shapes')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 3)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0 0,1 0 1,1 1 1,0 0 0)),'
        '((0 0 0,-1 0 -1,-1 -1 -1,0 0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Trianglies')

    # This second feature has an interior ring in it
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0 0,4 0 0,4 1 1,3 1 1,3 0 0),(3.5 0.25 0,'
        '3.75 0.25 0,3.75 0.5 0.1,3.5 0.5 0.1,3.5 0.25 0)),'
        '((4 4 100,4 5 101,5 4 101,4 4 100)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Prismy_and_Triangly')

    # This third feature is just a Polygon
    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((-2 0 -5,-2 1 -6,-1 1 -6,-2 0 -5)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Single_Triangly')

  def test_netcdf_dimension_labels_with_null(self):
    # Crashes with 4.1.3 of Ubuntu Precise
    if self.driver.GetMetadataItem('NETCDF_VERSION').startswith(
        '4.0.'
    ) or self.driver.GetMetadataItem('NETCDF_VERSION').startswith('4.1.'):
      self.skipTest('Test crashes with this libnetcdf version')

    with gdal.quiet_errors():
      self.assertIsNotNone(
          gdal.Open(self.getTestFilePath('dimension_labels_with_null.nc'))
      )

  def netcdf_write_multiple_layers(self, ofile, inputs, options=None):
    for i, input_file in enumerate(inputs):
      src = gdal.OpenEx(
          gdrivers_util.GetTestFilePath(input_file),
          gdal.OF_VECTOR,
      )
      self.assertIsNotNone(src)
      access_mode = 'append' if i > 0 else 'overwrite'
      gdal.VectorTranslate(
          ofile,
          src,
          format=self.driver_name,
          accessMode=access_mode,
          datasetCreationOptions=options or [],
      )

  def test_write_multiple_layers_one_nc(self):
    # tests writing multiple layers in NC3
    # each geometry container a layer
    # this also tests "update mode" for CF-1.8

    ofile = self.create_tempfile('out.nc').full_path
    self.netcdf_write_multiple_layers(
        ofile,
        inputs=(
            'netcdf-sg/write-tests/multipolygon_no_ir_write_test.json',
            'netcdf-sg/write-tests/point3D_write_test.json',
        ),
    )

    nc_tsrc = ogr.Open(ofile)
    self.assertEqual(nc_tsrc.GetLayerCount(), 2)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('mpoly_shape')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 0)),((3 0,4 1,3 1,3 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'DoubleTriangle')

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('point_collection')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 4)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POINT (0.5 -0.5 -1.5)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot1')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 -1 -0.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POINT (1.5 -1.5 0.5)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot3')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 -2 1.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot4')

  def test_write_multiple_layers_one_nc_NC4(self):
    # nearly identical to previous test except that
    # it writes to NC4, not NC3 (changing a file from NC3 to NC4)
    # and it writes them all at once (non update)

    ofile = self.create_tempfile('out.nc').full_path
    self.netcdf_write_multiple_layers(
        ofile,
        inputs=(
            'netcdf-sg/write-tests/multipolygon_no_ir_write_test.json',
            'netcdf-sg/write-tests/point3D_write_test.json',
        ),
    )

    src = gdal.OpenEx(ofile, gdal.OF_VECTOR)
    self.assertIsNotNone(src)

    ofile2 = self.create_tempfile('out2.nc').full_path
    gdal.VectorTranslate(
        ofile2,
        src,
        format=self.driver_name,
        datasetCreationOptions=['FORMAT=NC4'],
    )

    nc_tsrc = ogr.Open(ofile2)
    self.assertEqual(nc_tsrc.GetLayerCount(), 2)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('mpoly_shape')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 0)),((3 0,4 1,3 1,3 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'DoubleTriangle')

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('point_collection')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 4)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POINT (0.5 -0.5 -1.5)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot1')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 -1 -0.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POINT (1.5 -1.5 0.5)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot3')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 -2 1.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot4')

  def test_write_multiple_layers_one_nc_back_to_NC3(self):
    # nearly identical to previous test except that
    # it writes to from NC4 to NC3
    # and it writes them all at once (non update)
    # test_write_multiple_layers_one_nc writes one and then another in
    # update mode

    ofile = self.create_tempfile('out.nc').full_path
    self.netcdf_write_multiple_layers(
        ofile,
        inputs=(
            'netcdf-sg/write-tests/multipolygon_no_ir_write_test.json',
            'netcdf-sg/write-tests/point3D_write_test.json',
        ),
        options=['FORMAT=NC4'],
    )

    src = gdal.OpenEx(ofile, gdal.OF_VECTOR)
    self.assertIsNotNone(src)
    ofile2 = self.create_tempfile('mlnc_noupdate3.nc').full_path
    gdal.VectorTranslate(ofile2, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile2)
    self.assertEqual(nc_tsrc.GetLayerCount(), 2)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('mpoly_shape')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 2)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,1 0,1 1,0 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Triangle')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((3 0,4 0,4 1,3 0)),((3 0,4 1,3 1,3 0)))',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'DoubleTriangle')

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('point_collection')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 4)

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POINT (0.5 -0.5 -1.5)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot1')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 -1 -0.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot2')

    feat = layer.GetNextFeature()
    self.assertEqual(
        feat.GetGeometryRef().ExportToWkt(),
        'POINT (1.5 -1.5 0.5)',
    )
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot3')

    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 -2 1.5)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'FishingSpot4')

  def test_SG_NC3_field_write(self):
    # Tests all the NC3 field writing capabilities with
    # buffering.
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/field_test_nc3.nc'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    # Test layer properties
    layer = nc_tsrc.GetLayerByName('names_geometry')
    self.assertIsNotNone(layer)
    self.assertEqual(layer.GetFeatureCount(), 1)

    # Test each feature manually
    feat = layer.GetNextFeature()
    self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 -1)')
    self.assertEqual(feat.GetFieldAsString('NAMES'), 'Guage_1')
    self.assertEqual(feat.GetFieldAsInteger('IDS'), 0)
    self.assertEqual(feat.GetFieldAsInteger('NUM_1'), 1)
    self.assertEqual(feat.GetFieldAsInteger('NUM_2'), 2)
    self.assertEqual(feat.GetFieldAsDouble('FL'), 1.5)
    self.assertEqual(feat.GetFieldAsDouble('DBL'), 99.5)

  def test_states_full_layer_buffer_restrict_correctness(self):
    # Tests whether or not having the write buffer restriction
    # Writes correct data.
    # Note: this is different than the Yahara version in that it also tests
    # Correctness of writing buffered NC_CHARs and NC_STRINGs (NC4)

    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath('netcdf-sg/write-tests/cf1.8_states.json')
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        src,
        format=self.driver_name,
        layerCreationOptions=['BUFFER_SIZE=4096'],
    )
    ofile2 = self.create_tempfile('out2.nc').full_path
    gdal.VectorTranslate(ofile2, src, format=self.driver_name)

    fk_ds = ogr.Open(ofile)
    db_ds = ogr.Open(ofile2)

    fk_ds_layer = fk_ds.GetLayerByName('geometry_container')
    db_ds_layer = db_ds.GetLayerByName('geometry_container')
    self.assertIsNotNone(fk_ds_layer)
    self.assertIsNotNone(db_ds_layer)

    for _ in range(49):
      lft = fk_ds_layer.GetNextFeature()
      dft = db_ds_layer.GetNextFeature()
      self.assertTrue(lft.GetGeometryRef().Equal(dft.GetGeometryRef()))

  def test_empty_polygon_read_write(self):
    # Tests writing features to a layer of empty polygons
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/empty_polygon_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    nc_layer = nc_tsrc.GetLayerByName('places')
    self.assertEqual(nc_layer.GetFeatureCount(), 2)
    first = nc_layer.GetNextFeature()
    self.assertEqual(first.GetFieldAsString('NAMES'), 'Somewhere')
    self.assertEqual(
        first.GetGeometryRef().ExportToWkt(), 'POLYGON ((0 1,1 0,2 0,0 1))'
    )
    second = nc_layer.GetNextFeature()
    self.assertEqual(second.GetFieldAsString('NAMES'), 'Everywhere')
    self.assertTrue(second.GetGeometryRef().IsEmpty())

  def test_empty_multiline_read_write(self):
    # Tests writing features to a layer of empty polygons
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/empty_mline_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    nc_layer = nc_tsrc.GetLayerByName('places')
    self.assertEqual(nc_layer.GetFeatureCount(), 2)
    first = nc_layer.GetNextFeature()
    self.assertEqual(first.GetFieldAsString('NAMES'), 'Somewhere')
    self.assertEqual(
        first.GetGeometryRef().ExportToWkt(), 'MULTILINESTRING ((0 5,2 0))'
    )
    second = nc_layer.GetNextFeature()
    self.assertEqual(second.GetFieldAsString('NAMES'), 'Everywhere')
    self.assertTrue(second.GetGeometryRef().IsEmpty())

  def test_empty_multipolygon_read_write(self):
    # Tests writing features to a layer of empty polygons
    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath(
            'netcdf-sg/write-tests/empty_multipolygon_write_test.json'
        ),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(ofile, src, format=self.driver_name)

    nc_tsrc = ogr.Open(ofile)
    self.assertIsNotNone(nc_tsrc)

    nc_layer = nc_tsrc.GetLayerByName('places')
    self.assertEqual(nc_layer.GetFeatureCount(), 2)
    first = nc_layer.GetNextFeature()
    self.assertEqual(first.GetFieldAsString('NAMES'), 'Nowhere')
    self.assertTrue(first.GetGeometryRef().IsEmpty())
    second = nc_layer.GetNextFeature()
    self.assertEqual(second.GetFieldAsString('NAMES'), 'Somewhere')
    self.assertEqual(
        second.GetGeometryRef().ExportToWkt(),
        'MULTIPOLYGON (((0 0,2 0,2 2,0 2,0 0)))',
    )

  def test_states_full_layer_buffer_restrict_correctness_single_datum(self):
    # Single datum regression test

    src = gdal.OpenEx(
        gdrivers_util.GetTestFilePath('netcdf-sg/write-tests/cf1.8_states.json')
    )
    self.assertIsNotNone(src)
    self.assertEqual(src.GetLayerCount(), 1)

    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        src,
        format=self.driver_name,
        layerCreationOptions=['BUFFER_SIZE=4096'],
    )

    ofile2 = self.create_tempfile('out2.nc').full_path
    gdal.VectorTranslate(
        ofile2,
        src,
        format=self.driver_name,
        layerCreationOptions=['BUFFER_SIZE=4096', 'GROUPLESS_WRITE_BACK=YES'],
    )
    fk_ds = ogr.Open(ofile2)
    db_ds = ogr.Open(ofile)

    fk_ds_layer = fk_ds.GetLayerByName('geometry_container')
    db_ds_layer = db_ds.GetLayerByName('geometry_container')
    self.assertIsNotNone(fk_ds_layer)
    self.assertIsNotNone(db_ds_layer)

    for _ in range(49):
      lft = fk_ds_layer.GetNextFeature()
      dft = db_ds_layer.GetNextFeature()
      self.assertTrue(lft.GetGeometryRef().Equal(dft.GetGeometryRef()))

  def test_netcdf_uint16_netcdf4_without_fill(self):
    # This dataset was created with:
    # nc_def_var_fill(cdfid, nZId, NC_NOFILL, NULL)
    # Check that we don't report a nodata value
    ds = gdal.Open(self.getTestFilePath('uint16_netcdf4_without_fill.nc'))
    self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())

  def test_netcdf_sen3_sral_mwr_fake_standard_measurement(self):
    with gdal.quiet_errors():
      ds = gdal.OpenEx(
          self.getTestFilePath('sen3_sral_mwr_fake_standard_measurement.nc'),
          gdal.OF_RASTER,
      )
    self.assertIsNone(ds)

    ds = gdal.OpenEx(
        self.getTestFilePath('sen3_sral_mwr_fake_standard_measurement.nc'),
        gdal.OF_VECTOR,
    )
    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetLayerCount(), 3)

    lyr = ds.GetLayer(0)
    self.assertEqual(
        lyr.GetName(), 'sen3_sral_mwr_fake_standard_measurement_time_01'
    )
    self.assertIsNotNone(lyr.GetSpatialRef())
    self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 5)
    self.assertEqual(lyr.TestCapability(ogr.OLCFastFeatureCount), 1)
    self.assertEqual(lyr.TestCapability(ogr.OLCRandomRead), 1)
    self.assertEqual(lyr.TestCapability(ogr.OLCRandomWrite), 0)
    self.assertEqual(lyr.GetFeatureCount(), 2)
    expected_metadata = {
        'alt_01_comment': 'Altitude of satellite above the reference ellipsoid',
        'alt_01_long_name': 'altitude of the satellite : 1 Hz',
        'alt_01_standard_name': 'height_above_reference_ellipsoid',
        'alt_01_units': 'm',
        'orb_alt_rate_01_comment': (
            'The reference surface for the orbital altitude rate is the'
            ' combined mean_sea_surface/geoid surface. It is used to compute'
            ' the Doppler correction on the altimeter range'
        ),
        'orb_alt_rate_01_long_name': 'orbital altitude rate : 1 Hz',
        'orb_alt_rate_01_units': 'm/s',
        'surf_type_01_flag_meanings': (
            'ocean_or_semi_enclosed_sea enclosed_sea_or_lake'
            ' continental_ice land'
        ),
        'surf_type_01_flag_values': '{0,1,2,3}',
        'surf_type_01_long_name': 'surface type : 1 Hz',
        'time_01_calendar': 'gregorian',
        'time_01_long_name': 'UTC: 1 Hz',
        'time_01_standard_name': 'time',
        'time_01_units': 'seconds since 2000-01-01 00:00:00.0',
        'total_electron_content_01_long_name': (
            'Altimeter-derived total electron content (TECU) : 1 Hz'
        ),
        'total_electron_content_01_units': 'count',
    }
    self.assertEqual(lyr.GetMetadata_Dict(), expected_metadata)
    self.assertEqual(lyr.GetMetadataItem('alt_01_units'), 'm')
    f = lyr.GetNextFeature()
    self.assertAlmostEqual(f.GetGeometryRef().GetX(), 2.234567, delta=1e-7)
    self.assertAlmostEqual(f.GetGeometryRef().GetY(), 49.234567, delta=1e-7)
    self.assertEqual(f['time_01'], 1.25)
    self.assertFalse(f.IsFieldSet('surf_type_01'))
    self.assertFalse(f.IsFieldSet('orb_alt_rate_01'))
    self.assertFalse(f.IsFieldSet('total_electron_content_01'))
    f = lyr.GetNextFeature()
    self.assertEqual(f['time_01'], 2.25)
    self.assertEqual(f['surf_type_01'], 1)
    self.assertEqual(f['orb_alt_rate_01'], 0.01)
    self.assertEqual(f['total_electron_content_01'], 10000000000.0)
    self.assertIsNone(lyr.GetNextFeature())
    self.assertIsNone(lyr.GetNextFeature())
    lyr.ResetReading()
    self.assertIsNotNone(lyr.GetNextFeature())

    lyr.SetSpatialFilterRect(-50, -50, -50, -50)
    lyr.ResetReading()
    self.assertIsNone(lyr.GetNextFeature())
    self.assertEqual(lyr.GetFeatureCount(), 0)
    lyr.SetSpatialFilter(None)

    lyr.SetAttributeFilter('0 = 1')
    lyr.ResetReading()
    self.assertIsNone(lyr.GetNextFeature())

    self.assertIsNone(lyr.GetFeature(0))
    self.assertEqual(lyr.GetFeature(1).GetFID(), 1)
    self.assertIsNone(lyr.GetFeature(3))

    lyr = ds.GetLayer(1)
    self.assertEqual(
        lyr.GetName(), 'sen3_sral_mwr_fake_standard_measurement_time_20_ku'
    )
    f = lyr.GetNextFeature()
    self.assertFalse(f.IsFieldSet('nb_stack_20_ku'))
    f = lyr.GetNextFeature()
    self.assertEqual(f['nb_stack_20_ku'], 1)

  def test_netcdf_chunked_multiple(self):
    ds = gdal.Open(self.getTestFilePath('byte_chunked_multiple.nc'))
    self.assertEqual(ds.GetRasterBand(1).GetBlockSize(), [10, 10])
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def test_netcdf_chunked_not_multiple(self):
    ds = gdal.Open(self.getTestFilePath('byte_chunked_not_multiple.nc'))
    self.assertEqual(ds.GetRasterBand(1).GetBlockSize(), [15, 6])
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def test_netcdf_create(self):
    ofile = self.create_tempfile('out.nc').full_path
    with self.driver.Create(ofile, 2, 2) as ds:
      ds.SetGeoTransform([2, 0.1, 0, 49, 0, -0.1])
      ds.GetRasterBand(1).WriteRaster(0, 0, 2, 2, b'ABCD')
    with gdal.Open(ofile) as ds:
      self.assertIterAlmostEqual(
          ds.GetGeoTransform(), [2, 0.1, 0, 49, 0, -0.1], delta=1e-10
      )
      self.assertEqual(ds.GetRasterBand(1).ReadRaster(), b'ABCD')

  def test_netcdf_sg1_8_max_variable_with_max_width_string_field_no_warning(
      self,
  ):
    ofile = self.create_tempfile('out.nc').full_path
    gdal.VectorTranslate(
        ofile,
        gdrivers_util.GetTestFilePath('../../ogr/testdata/shape/poly/poly.shp'),
        format=self.driver_name,
    )

    gdal.ErrorReset()
    # Check that opening in raster/vector mode doesn't emit warning
    with gdal.OpenEx(ofile) as ds:
      self.assertEqual(gdal.GetLastErrorType(), 0)
      self.assertIsNotNone(ds)
      self.assertEqual(ds.GetLayerCount(), 1)

  # Test opening a netCDF 4 file whose HDF5 signature is not at the beginning.
  def test_netcdf_hdf5_signature_not_at_beginning(self):
    # Works at least with since netCDF 4.7
    version = self.driver.GetMetadataItem('NETCDF_VERSION').split('.')
    if int(version[0]) * 100 + int(version[1]) < 407:
      self.skipTest('Test requires netCDF >= 4.7')

    ds = gdal.Open(self.getTestFilePath('byte_hdf5_starting_at_offset_1024.nc'))
    self.assertIsNotNone(ds)

  # Test opening a /vsimem/ file.
  def test_netcdf_open_vsimem(self):
    filepath = self.getTestFilePath('short_as_unsigned.nc')
    self.CheckOpen(filepath)
    dst_filename = '/vsimem/test_netcdf_mem.nc'
    with open(filepath, 'rb') as f:
      gdal.FileFromMemBuffer(dst_filename, f.read())
    src = gdal.Open(dst_filename, gdal.GA_ReadOnly)
    self.assertIsNotNone(src)
    gdal.Unlink(dst_filename)
    self.assertEqual(src.GetRasterBand(1).Checksum(), 20)

  # Test opening a file that has coordinates but not georeferenced
  # indexing variables.
  def test_netcdf_open_coords_no_georef_indexing_variables(self):
    filepath = self.getTestFilePath('sentinel5p_fake.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    self.assertIsNone(ds.GetGeoTransform(can_return_null=True))
    self.assertIsNotNone(ds.GetMetadata('GEOLOCATION'))

  # Test opening a file that has metadata ala Sentinel 5.
  def test_netcdf_metadata_sentinel5(self):
    filepath = self.getTestFilePath('fake_ISO_METADATA.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)
    self.assertIn('json:ISO_METADATA', ds.GetMetadataDomainList())
    md = ds.GetMetadata_List('json:ISO_METADATA')
    self.assertIsNotNone(md)
    md = md[0]
    expected = {
        'foo': 'bar',
        'bar': ['bar#1', 'bar#2'],
        'grp': {'foo': 1.5},
        'array': [{'foo': 'bar1'}, {'foo': 'bar2'}],
    }
    self.assertEqual(json.loads(md), expected)

    ds = gdal.OpenEx(filepath, gdal.OF_MULTIDIM_RASTER)
    self.assertIsNotNone(ds)
    rg = ds.GetRootGroup()
    self.assertEmpty(rg.GetGroupNames())
    self.assertIn(
        'ISO_METADATA',
        [attr.GetName() for attr in rg.GetAttributes()],
    )
    attr = rg.GetAttribute('ISO_METADATA')
    self.assertIsNotNone(attr)
    self.assertEqual(attr.GetDataType().GetSubType(), gdal.GEDTST_JSON)

    j = gdal.MultiDimInfo(filepath)
    self.assertIn('attributes', j)
    self.assertIn('ISO_METADATA', j['attributes'])
    self.assertEqual(j['attributes']['ISO_METADATA'], expected)

  # Test opening a file with particular georeferencing encoding.
  def test_netcdf_modis_array(self):
    filepath = self.getTestFilePath('MODIS_ARRAY.nc')
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds.GetGeoTransform(can_return_null=True))
    self.assertIsNotNone(ds.GetSpatialRef())

  # Test import/export of Polar Stereographic Variant A (with scale factor).
  def test_netcdf_polar_stereographic_variant_a(self):
    filepath = self.getTestFilePath('polar_stero_variant_a.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(
        ds.GetSpatialRef().ExportToProj4(),
        '+proj=stere +lat_0=90 +lon_0=-100 +k=0.93301243 +x_0=4245000'
        ' +y_0=5295000 +R=6371229 +units=m +no_defs',
    )

    tmp_path = self.create_tempdir()
    ofile = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.Translate(ofile, ds, format='netCDF')
    with gdal.Open(ofile) as ds:
      self.assertEqual(
          ds.GetSpatialRef().ExportToProj4(),
          '+proj=stere +lat_0=90 +lon_0=-100 +k=0.93301243 +x_0=4245000'
          ' +y_0=5295000 +R=6371229 +units=m +no_defs',
      )

  # Test import/export of Polar Stereographic Variant B (with latitude of true
  # scale).
  def test_netcdf_polar_stereographic_variant_b(self):
    filepath = self.getTestFilePath('polar_stero_variant_b.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(
        ds.GetSpatialRef().ExportToProj4(),
        '+proj=stere +lat_0=90 +lat_ts=59.9999376869521 +lon_0=-100'
        ' +x_0=4245000 +y_0=5295000 +R=6371229 +units=m +no_defs',
    )

    tmp_path = self.create_tempdir()
    ofile = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.Translate(ofile, ds, format='netCDF')
    with gdal.Open(ofile) as ds:
      self.assertEqual(
          ds.GetSpatialRef().ExportToProj4(),
          '+proj=stere +lat_0=90 +lat_ts=59.9999376869521 +lon_0=-100'
          ' +x_0=4245000 +y_0=5295000 +R=6371229 +units=m +no_defs',
      )

  # Test /vsi access through userfaultfd.
  def has_working_userfaultfd(self):
    return (
        gdal.GetDriverByName('netCDF').GetMetadataItem(gdal.DCAP_VIRTUALIO)
        is not None
    )

  def test_netcdf_open_userfaultfd(self):
    # Test /vsi access through userfaultfd
    tmp_path = self.create_tempdir()
    ofile = os.path.join(tmp_path.full_path, 'out.zip')
    f = gdal.VSIFOpenL(f'/vsizip/{ofile}/test.nc', 'wb')
    self.assertTrue(f)
    data = open(self.getTestFilePath('byte_no_cf.nc'), 'rb').read()
    gdal.VSIFWriteL(data, 1, len(data), f)
    gdal.VSIFCloseL(f)

    # Can only work on Linux, with some kernel versions...
    # not in Docker by default so mostly test that we don't crash
    if self.has_working_userfaultfd():
      self.assertIsNotNone(gdal.Open(f'/vsizip/{ofile}/test.nc'))
    else:
      with gdal.quiet_errors():
        self.assertIsNone(gdal.Open(f'/vsizip/{ofile}/test.nc'))

  def test_netcdf_write_4D(self):
    # Create in-memory file with required metadata to define the extra >2D
    # dimensions
    size_z = 2
    size_time = 3
    src_ds = gdal.GetDriverByName('MEM').Create('', 4, 3, size_z * size_time)
    src_ds.SetMetadataItem('NETCDF_DIM_EXTRA', '{time,Z}')
    # 6 is NC_DOUBLE
    src_ds.SetMetadataItem('NETCDF_DIM_Z_DEF', f'{{{size_z},6}}')
    src_ds.SetMetadataItem('NETCDF_DIM_Z_VALUES', '{1.25,2.50}')
    src_ds.SetMetadataItem('Z#axis', 'Z')
    src_ds.SetMetadataItem('NETCDF_DIM_time_DEF', f'{{{size_time},6}}')
    src_ds.SetMetadataItem('NETCDF_DIM_time_VALUES', '{1,2,3}')
    src_ds.SetMetadataItem('time#axis', 'T')
    src_ds.SetGeoTransform([2, 1, 0, 49, 0, -1])

    # Create netCDF file
    tmpfilename = self.create_tempfile('test_netcdf_write_4D.nc').full_path
    gdal.GetDriverByName('netCDF').CreateCopy(tmpfilename, src_ds)

    # Checks
    with gdal.Open(tmpfilename) as ds:
      self.assertEqual(ds.RasterCount, size_z * size_time)
      self.assertEqual(ds.GetMetadataItem('NETCDF_DIM_EXTRA'), '{time,Z}')
      self.assertEqual(ds.GetMetadataItem('NETCDF_DIM_Z_VALUES'), '{1.25,2.5}')
      self.assertEqual(ds.GetMetadataItem('NETCDF_DIM_time_VALUES'), '{1,2,3}')
    gdal.Unlink(tmpfilename)

  def test_netcdf__crs_wkt(self):
    filepath = self.getTestFilePath('netcdf_crs_wkt.nc')
    ds = gdal.Open(filepath)
    self.assertTrue(ds.GetSpatialRef().IsGeographic())

  def test_netcdf_default_metadata(self):
    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)

    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.GetDriverByName('netCDF').CreateCopy(tmpfilename, src_ds)
    with gdal.Open(tmpfilename) as ds:
      self.assertEqual(
          ds.GetMetadataItem('NC_GLOBAL#GDAL'), gdal.VersionInfo('')
      )
      self.assertIn('GDAL CreateCopy', ds.GetMetadataItem('NC_GLOBAL#history'))
      self.assertTrue(
          ds.GetMetadataItem('NC_GLOBAL#Conventions').startswith('CF')
      )

  def test_netcdf_default_metadata_with_existing_history_and_conventions(self):
    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)
    src_ds.SetMetadataItem('NC_GLOBAL#history', 'past history')
    src_ds.SetMetadataItem('NC_GLOBAL#Conventions', 'my conventions')

    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.GetDriverByName('netCDF').CreateCopy(tmpfilename, src_ds)
    with gdal.Open(tmpfilename) as ds:
      self.assertIn('GDAL CreateCopy', ds.GetMetadataItem('NC_GLOBAL#history'))
      self.assertIn('past history', ds.GetMetadataItem('NC_GLOBAL#history'))
      self.assertEqual(
          ds.GetMetadataItem('NC_GLOBAL#Conventions'),
          'my conventions',
      )

  def test_netcdf_default_metadata_disabled(self):
    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)

    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.GetDriverByName('netCDF').CreateCopy(
        tmpfilename,
        src_ds,
        options=['WRITE_GDAL_VERSION=NO', 'WRITE_GDAL_HISTORY=NO'],
    )
    with gdal.Open(tmpfilename) as ds:
      self.assertIsNone(ds.GetMetadataItem('NC_GLOBAL#GDAL'))
      self.assertIsNone(ds.GetMetadataItem('NC_GLOBAL#history'))

  def test_netcdf_update_metadata(self):
    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')
    with gdal.GetDriverByName('netCDF').Create(tmpfilename, 2, 2) as ds:
      ds.GetRasterBand(1).SetMetadata({'foo': 'bar'})
      ds.SetMetadata({
          'NC_GLOBAL#bar': 'baz',
          'another_item': 'some_value',
          'bla#ignored': 'ignored',
      })

    with gdal.Open(tmpfilename) as ds:
      self.assertEqual(ds.GetRasterBand(1).GetMetadataItem('foo'), 'bar')
      self.assertEqual(ds.GetMetadataItem('NC_GLOBAL#bar'), 'baz')
      self.assertEqual(
          ds.GetMetadataItem('NC_GLOBAL#GDAL_another_item'),
          'some_value',
      )
      self.assertIsNone(ds.GetMetadataItem('bla#ignored'))

  # Test reading a GMT generated file that doesn't completely follow
  # netCDF CF conventions regarding axis naming
  def test_netcdf_read_gmt_file(self):
    filepath = self.getTestFilePath('gmt_file.nc')
    ds = gdal.Open(filepath)
    gt = ds.GetGeoTransform()
    self.assertIterAlmostEqual(
        gt,
        (-34.6671666666667, 0.001, 0.0, 35.58483333333329, 0.0, -0.001),
        delta=1e-9,
    )

  def test_netcdf_read_int64(self):
    filepath = self.getTestFilePath('int64.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(ds.GetRasterBand(1).DataType, gdal.GDT_Int64)
    self.assertEqual(
        struct.unpack('q' * 4, ds.ReadRaster()),
        (
            10000000001,
            1,
            -10000000000,
            10000000000,
        ),
    )

  def test_netcdf_write_int64(self):
    src_ds = gdal.Open(self.getTestFilePath('int64.nc'))
    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.GetDriverByName('netCDF').CreateCopy(tmpfilename, src_ds)
    with gdal.Open(tmpfilename) as ds:
      self.assertEqual(ds.GetRasterBand(1).DataType, gdal.GDT_Int64)
      self.assertEqual(
          struct.unpack('q' * 4, ds.ReadRaster()),
          (
              10000000001,
              1,
              -10000000000,
              10000000000,
          ),
      )

  def test_netcdf_read_uint64(self):
    filepath = self.getTestFilePath('uint64.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(ds.GetRasterBand(1).DataType, gdal.GDT_UInt64)
    self.assertEqual(
        struct.unpack('Q' * 4, ds.ReadRaster()),
        (10000000001, 1, 0, 10000000000),
    )

  def test_netcdf_write_uint64(self):
    src_ds = gdal.Open(self.getTestFilePath('uint64.nc'))
    tmp_path = self.create_tempdir()
    tmpfilename = os.path.join(tmp_path.full_path, 'out.nc')
    gdal.GetDriverByName('netCDF').CreateCopy(tmpfilename, src_ds)
    with gdal.Open(tmpfilename) as ds:
      self.assertEqual(ds.GetRasterBand(1).DataType, gdal.GDT_UInt64)
      self.assertEqual(
          struct.unpack('Q' * 4, ds.ReadRaster()),
          (10000000001, 1, 0, 10000000000),
      )

  def test_netcdf_write_uint64_nodata(self):
    tmp_path = self.create_tempdir()
    filename = os.path.join(tmp_path.full_path, 'out.nc')
    with gdal.GetDriverByName('netCDF').Create(
        filename, 1, 1, 1, gdal.GDT_UInt64
    ) as ds:
      val = (1 << 64) - 1
      self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(val), 0)  # CE_None

    filename_copy = os.path.join(tmp_path.full_path, 'out2.nc')
    with gdal.Open(filename) as ds:
      self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), val)
      gdal.GetDriverByName('netCDF').CreateCopy(filename_copy, ds)

    with gdal.Open(filename_copy) as ds:
      self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), val)

  def test_netcdf_write_int64_nodata(self):
    tmp_path = self.create_tempdir()
    filename = os.path.join(tmp_path.full_path, 'out.nc')
    with gdal.GetDriverByName('netCDF').Create(
        filename, 1, 1, 1, gdal.GDT_Int64
    ) as ds:
      val = -(1 << 63)
      self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(val), 0)  # CE_None

    filename_copy = os.path.join(tmp_path.full_path, 'out2.nc')
    with gdal.Open(filename) as ds:
      self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), val)
      gdal.GetDriverByName('netCDF').CreateCopy(filename_copy, ds)

    with gdal.Open(filename_copy) as ds:
      self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), val)

  def test_netcdf_read_geogcrs_component_names(self):
    filepath = self.getTestFilePath('geogcrs_component_names.nc')
    ds = gdal.Open(filepath)
    srs = ds.GetSpatialRef()
    self.assertEqual(srs.GetAttrValue('GEOGCS'), 'WGS 84')
    self.assertEqual(srs.GetAttrValue('GEOGCS|DATUM'), 'WGS_1984')
    self.assertEqual(srs.GetAttrValue('GEOGCS|DATUM|SPHEROID'), 'WGS 84')
    self.assertEqual(srs.GetAttrValue('GEOGCS|PRIMEM'), 'Greenwich')

  def test_netcdf_stats(self):
    src_ds = gdal.Open(gdrivers_util.GetTestFilePath('gtiff/byte.tif'))
    tmp_path = self.create_tempdir()
    filename = os.path.join(tmp_path.full_path, 'out.nc')

    with gdal.config_option('GDAL_PAM_ENABLED', 'YES'):
      gdal.GetDriverByName('netCDF').CreateCopy(filename, src_ds)

      # Reopen in update mode so PAM can write the .aux.xml file
      with gdal.Open(filename, gdal.GA_Update) as ds:
        self.assertIsNotNone(ds)

        gdal.ErrorReset()
        stats = ds.GetRasterBand(1).ComputeStatistics(False)
        self.assertIterAlmostEqual(
            stats,
            [74.0, 255.0, 126.765, 22.928470838675658],
        )

      aux_file = f'{filename}.aux.xml'
      self.assertIsNotNone(gdal.VSIStatL(aux_file))

      # Reopen to check if statistics were loaded from PAM
      with gdal.Open(filename) as ds:
        self.assertEqual(
            float(ds.GetRasterBand(1).GetMetadataItem('STATISTICS_MINIMUM')),
            74.0,
        )

  def test_netcdf_short_as_unsigned(self):
    # https://github.com/OSGeo/gdal/issues/6352

    filepath = self.getTestFilePath('short_as_unsigned.nc')
    self.CheckOpen(filepath)
    self.assertEqual(gdal.GDT_UInt16, self.src.GetRasterBand(1).DataType)  # pyrefly: ignore[missing-attribute]

    expected_metadata = {
        'NETCDF_VARNAME': 'Band1',
        '_FillValue': '65535',
        '_Unsigned': 'true',
        'valid_range': '{1,65533}',
    }
    self.assertEqual(expected_metadata, self.src.GetRasterBand(1).GetMetadata())  # pyrefly: ignore[missing-attribute]

    expected_values = (65532, 65533, 65535, 65535, 65535, 1, 2)
    result = struct.unpack('H' * 7, self.src.GetRasterBand(1).ReadRaster())  # pyrefly: ignore[missing-attribute]
    self.assertEqual(expected_values, result)

    src = gdal.OpenEx(filepath, open_options=['HONOUR_VALID_RANGE=NO'])
    result = struct.unpack('H' * 7, src.GetRasterBand(1).ReadRaster())
    expected_values = (65532, 65533, 65534, 65535, 0, 1, 2)
    self.assertEqual(expected_values, result)

    # TODO: b/430052067 - Get the modify section of this test to work
    # https://github.com/OSGeo/gdal/blob/0b6e5ab467b39b6cfb1d8d28d2ea60a0d2169452/autotest/gdrivers/netcdf.py#L6094

  # Test https://github.com/OSGeo/gdal/issues/6367
  def test_netcdf_read_unrelated_dim(self):
    filepath = self.getTestFilePath('test_not_report_unrelated_dim.nc')
    ds = gdal.Open(filepath)

    # Test that "unrelated_dim" metadata is not reported
    self.assertEqual(ds.GetMetadata(), {'Band1#foo': 'bar'})

  def test_netcdf_read_missing_value_text_numeric(self):
    filepath = self.getTestFilePath('missing_value_text_numeric.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 12)

  def test_netcdf_read_missing_value_text_non_numeric(self):
    filepath = self.getTestFilePath('missing_value_text_non_numeric.nc')
    ds = gdal.Open(filepath)
    self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())

  def test_netcdf_read_cf_xy_latlon_crs_wkt(self):
    # note: contains dummy values in lat and lon variables
    filepath = self.getTestFilePath('cf_xy_latlon_crs_wkt.nc')
    ds = gdal.Open(filepath)
    self.assertEqual(
        ds.GetGeoTransform(), (3500000.0, 1000.0, 0.0, 2102000.0, 0.0, -1000.0)
    )

  # Test that a user receives a warning when it queries GetMetadataItem(
  # "PIXELTYPE", "IMAGE_STRUCTURE").
  def test_netcdf_warning_get_metadata_item_PIXELTYPE(self):
    filepath = self.getTestFilePath('byte_no_cf.nc')
    ds = gdal.Open(filepath)
    with gdal.quiet_errors():
      ds.GetRasterBand(1).GetMetadataItem('PIXELTYPE', 'IMAGE_STRUCTURE')
    self.assertEqual(
        gdal.GetLastErrorMsg(),
        'Starting with GDAL 3.7, PIXELTYPE=SIGNEDBYTE is no longer used to'
        ' signal signed 8-bit raster. Change your code to test for the new'
        ' GDT_Int8 data type instead.',
    )

  def test_netcdf_read_actual_range_with_order_different_than_latitude(self):
    filepath = self.getTestFilePath(
        'actual_range_with_order_different_than_latitude.nc'
    )
    ds = gdal.Open(filepath)
    self.assertIterAlmostEqual(
        ds.GetGeoTransform(),
        (-150.4, 0.05, 0.0, -16.85, 0.0, -0.05),
        delta=1e-4,
    )
    self.assertIterAlmostEqual(
        struct.unpack('d' * 4, ds.ReadRaster()),
        (-1.51, -1.53, -1.54, -1.55),
        delta=1e-4,
    )

  # Test opening a dataset that has a variable with ':' in its name.
  def test_netcdf_read_var_with_column(self):
    filepath = self.getTestFilePath('var_with_column.nc')
    ds = gdal.Open(filepath)
    self.assertTrue(ds)
    subds = ds.GetSubDatasets()
    self.assertEqual(subds[0][0], f'NETCDF:"{filepath}":"VAR:NAME"')
    ds = gdal.Open(subds[0][0])
    self.assertTrue(ds)

  # Test opening a dataset with lon, lat indexing but with irregular spacing.
  def test_netcdf_read_lon_lat_indexed_irregularly_spaced(self):
    filepath = self.getTestFilePath('GLMELT_4X5.OCN.nc')
    ds = gdal.Open(filepath)
    self.assertTrue(ds)
    self.assertIsNone(ds.GetGeoTransform(can_return_null=1))
    geolocation = ds.GetMetadata('GEOLOCATION')
    self.assertEqual(
        geolocation,
        {
            'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
            'LINE_OFFSET': '0',
            'LINE_STEP': '1',
            'PIXEL_OFFSET': '0',
            'PIXEL_STEP': '1',
            'SRS': (
                'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",'
                + '6378137,298.257223563,AUTHORITY["EPSG","7030"]],AUTHORITY['
                + '"EPSG","6326"]],PRIMEM["Greenwich",0,AUTHORITY["EPSG","8901"]],'
                + 'UNIT["degree",0.0174532925199433,AUTHORITY["EPSG","9122"]],'
                + 'AXIS["Latitude",NORTH],AXIS["Longitude",EAST],'
                + 'AUTHORITY["EPSG","4326"]]'
            ),
            'X_BAND': '1',
            'X_DATASET': f'NETCDF:"{filepath}":lon',
            'Y_BAND': '1',
            'Y_DATASET': f'NETCDF:"{filepath}":lat',
        },
    )

  # Test opening a dataset with invalid min_valid/max_valid attributes,
  # which are scaled instead of being in the raw data type.
  def test_netcdf_read_invalid_valid_min_valid_max(self):
    filepath = self.getTestFilePath('invalid_valid_min_valid_max.nc')
    gdal.ErrorReset()
    with gdal.quiet_errors():
      ds = gdal.Open(filepath)
    self.assertEqual(gdal.GetLastErrorType(), gdal.CE_Warning)
    self.assertEqual(struct.unpack('i' * 4, ds.ReadRaster()), (-9999, 0, 1, 2))

  # Test resolving variable name from a give group.
  # In practice, this may occur with CF-Convention when the 'grid_mapping'
  # attribute of a variable in a group references a variable in another group.
  # Example in real life: level-1c data from sensor FCI on Meteosat Third
  # Generation satellites.
  def test_netcdf_resolve_var_name(self):
    filepath = self.getTestFilePath('resolve_var_name.nc')
    ds = gdal.Open(
        f'NETCDF:"{filepath}":/data/vis_08/measured/effective_radiance'
    )
    self.assertTrue(ds)
    sr = ds.GetSpatialRef()
    self.assertTrue(sr)
    self.assertEqual(
        sr.ExportToProj4(),
        '+proj=geos +lon_0=0 +h=35786400 +x_0=0 +y_0=0 +ellps=WGS84'
        + ' +units=m +no_defs',
    )

  # Test opening a L2 NASA ocean colour variable and check we get a geolocation
  # array.
  def test_netcdf_NASA_L2_Ocean(self):
    filepath = self.getTestFilePath(
        'fake_SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc'
    )
    ds = gdal.Open(f'NETCDF:"{filepath}":/geophysical_data/aot_862')
    md = ds.GetMetadata('GEOLOCATION')
    self.assertEqual(
        md,
        {
            'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
            'LINE_OFFSET': '0',
            'LINE_STEP': '1',
            'PIXEL_OFFSET': '0',
            'PIXEL_STEP': '1',
            'SRS': (
                'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,'
                + '298.257223563,AUTHORITY["EPSG","7030"]],AUTHORITY["EPSG",'
                + '"6326"]],PRIMEM["Greenwich",0,AUTHORITY["EPSG","8901"]],'
                + 'UNIT["degree",0.0174532925199433,AUTHORITY["EPSG","9122"]],'
                + 'AXIS["Latitude",NORTH],AXIS["Longitude",EAST],'
                + 'AUTHORITY["EPSG","4326"]]'
            ),
            'X_BAND': '1',
            'X_DATASET': f'NETCDF:"{filepath}":/navigation_data/longitude',
            'Y_BAND': '1',
            'Y_DATASET': f'NETCDF:"{filepath}":/navigation_data/latitude',
        },
    )

  # Test opening a EUMETSAT OSI SAF product with a proj4_string and
  # geospatial_bounds_crs attributes.
  def test_netcdf_proj4string_geospatial_bounds_crs(self):
    # Simplified version of
    # https://thredds.met.no/thredds/catalog/osisaf/met.no/reprocessed/ice/drift_455m_files/merged/2020/12/catalog.html?dataset=osisaf/met.no/reprocessed/ice/drift_455m_files/merged/2020/12/ice_drift_nh_ease2-750_cdr-v1p0_24h-202012211200.nc
    filepath = self.getTestFilePath(
        'ice_drift_nh_ease2-750_cdr-v1p0_24h-202012211200_simplified.nc'
    )
    ds = gdal.Open(f'NETCDF:"{filepath}":t0')
    self.assertIsNone(ds.GetMetadataItem('xc#units'))
    self.assertIsNone(ds.GetMetadataItem('yc#units'))
    self.assertIterAlmostEqual(
        ds.GetGeoTransform(),
        (-5400000.0, 75000.0, 0.0, 5400000.0, 0.0, -75000.0),
    )
    self.assertEqual(ds.GetSpatialRef().GetAuthorityCode(None), '6931')

  # Test opening a NASA EMIT L2A dataset and check we get correct dimension
  # mapping and a geolocation array.
  def test_netcdf_NASA_EMIT_L2A(self):
    # Original dataset is
    # https://data.lpdaac.earthdatacloud.nasa.gov/lp-prod-protected/EMITL2ARFL.001/EMIT_L2A_RFL_001_20220903T163129_2224611_012/EMIT_L2A_RFL_001_20220903T163129_2224611_012.nc
    filepath = self.getTestFilePath('fake_EMIT_L2A.nc')
    ds = gdal.Open(f'NETCDF:"{filepath}":reflectance')
    self.assertEqual(ds.RasterXSize, 2)
    self.assertEqual(ds.RasterYSize, 2)
    self.assertEqual(ds.RasterCount, 2)
    self.assertEqual(
        ds.GetRasterBand(1).ReadRaster(),
        struct.pack('f' * 4, 30, 40, 10, 20),
    )
    self.assertEqual(
        ds.GetRasterBand(2).ReadRaster(),
        struct.pack('f' * 4, -30, -40, -10, -20),
    )

    md = ds.GetMetadata('GEOLOCATION')
    self.assertEqual(
        md,
        {
            'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
            'LINE_OFFSET': '0',
            'LINE_STEP': '1',
            'PIXEL_OFFSET': '0',
            'PIXEL_STEP': '1',
            'SRS': (
                'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",'
                + '6378137,298.257223563,AUTHORITY["EPSG","7030"]],'
                + 'AUTHORITY["EPSG","6326"]],PRIMEM["Greenwich",0,'
                + 'AUTHORITY["EPSG","8901"]],UNIT["degree",0.0174532925199433,'
                + 'AUTHORITY["EPSG","9122"]],AXIS["Latitude",NORTH],'
                + 'AXIS["Longitude",EAST],AUTHORITY["EPSG","4326"]]'
            ),
            'X_BAND': '1',
            'X_DATASET': f'NETCDF:"{filepath}":/location/lon',
            'Y_BAND': '1',
            'Y_DATASET': f'NETCDF:"{filepath}":/location/lat',
        },
    )

  # Test opening a NASA EMIT L2B_MIN dataset and check we get correct dimension
  # mapping and a geolocation array.
  def test_netcdf_NASA_EMIT_L2B_MIN(self):
    # Genuine dataset can be found at
    # https://search.earthdata.nasa.gov/search?q=C2408034484-LPCLOUD
    filepath = self.getTestFilePath('fake_EMIT_L2B_MIN.nc')
    ds = gdal.Open(f'NETCDF:"{filepath}":some_var')
    self.assertEqual(ds.RasterXSize, 2)
    self.assertEqual(ds.RasterYSize, 2)
    self.assertEqual(ds.RasterCount, 1)
    self.assertEqual(
        ds.GetRasterBand(1).ReadRaster(), struct.pack('f' * 4, 30, 40, 10, 20)
    )

    md = ds.GetMetadata('GEOLOCATION')
    self.assertEqual(
        md,
        {
            'GEOREFERENCING_CONVENTION': 'PIXEL_CENTER',
            'LINE_OFFSET': '0',
            'LINE_STEP': '1',
            'PIXEL_OFFSET': '0',
            'PIXEL_STEP': '1',
            'SRS': (
                'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,'
                + '298.257223563,AUTHORITY["EPSG","7030"]],AUTHORITY["EPSG",'
                + '"6326"]],PRIMEM["Greenwich",0,AUTHORITY["EPSG","8901"]],'
                + 'UNIT["degree",0.0174532925199433,AUTHORITY["EPSG","9122"]],'
                + 'AXIS["Latitude",NORTH],AXIS["Longitude",EAST],'
                + 'AUTHORITY["EPSG","4326"]]'
            ),
            'X_BAND': '1',
            'X_DATASET': f'NETCDF:"{filepath}":/location/lon',
            'Y_BAND': '1',
            'Y_DATASET': f'NETCDF:"{filepath}":/location/lat',
        },
    )

  # Test gdal subdataset informational functions.
  @parameterized.named_parameters(
      (
          '1',
          'NETCDF:"data/netcdf/SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc":/navigation_data/longitude',
          'data/netcdf/SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc',
          '/navigation_data/longitude',
      ),
      (
          '2',
          'NETCDF:data/netcdf/SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc:/navigation_data/longitude',
          'data/netcdf/SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc',
          '/navigation_data/longitude',
      ),
      (
          '3',
          (
              r'NETCDF:"C:\data\netcdf\quoted'
              r' \"SNPP_VIIRS.20230406T024200\".L2.OC.NRT.nc":/navigation_data/longitude'
          ),
          r'C:\data\netcdf\quoted "SNPP_VIIRS.20230406T024200".L2.OC.NRT.nc',
          '/navigation_data/longitude',
      ),
      (
          '4',
          r'NETCDF:C:\SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc:/navigation_data/longitude',
          r'C:\SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc',
          '/navigation_data/longitude',
      ),
      (
          '5',
          r'NETCDF:"C:\SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc":/navigation_data/longitude',
          r'C:\SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc',
          '/navigation_data/longitude',
      ),
      (
          '6',
          r'NETCDF:"/vsicurl/https://www.ncei.noaa.gov/data/sea-surface-temperature-optimum-interpolation/v2.1/access/avhrr/202202/oisst-avhrr-v02r01.20220218.nc":/navigation_data/longitude',
          r'/vsicurl/https://www.ncei.noaa.gov/data/sea-surface-temperature-optimum-interpolation/v2.1/access/avhrr/202202/oisst-avhrr-v02r01.20220218.nc',
          '/navigation_data/longitude',
      ),
      (
          '7',
          r'NETCDF:a:/navigation_data/longitude',
          r'a:/navigation_data/longitude',
          '',
      ),
      (
          '8',
          r'NETCDF:a:/navigation_data/longitude:ubyte_var',
          r'a:/navigation_data/longitude',
          'ubyte_var',
      ),
      (
          '9',
          r'NETCDF:"D:/a/_temp/msys64/tmp/tmpnygpj99n/alldatatypes.nc":ubyte_var',
          r'D:/a/_temp/msys64/tmp/tmpnygpj99n/alldatatypes.nc',
          'ubyte_var',
      ),
      (
          '10',
          r'NETCDF:https://www.ncei.noaa.gov/data/sample.nc',
          r'https://www.ncei.noaa.gov/data/sample.nc',
          '',
      ),
      (
          '11',
          r'NETCDF:"data/netcdf/var_with_column.nc":"VAR:NAME"',
          r'data/netcdf/var_with_column.nc',
          'VAR:NAME',
      ),
      (
          '12',
          # This is an actual error in the test path (the trailing ")
          # but the driver should handle it correctly
          r'NETCDF:data/netcdf/resolve_var_name.nc:/data/vis_08/measured/effective_radiance"',
          r'data/netcdf/resolve_var_name.nc',
          '/data/vis_08/measured/effective_radiance',
      ),
      ('13', '', '', ''),
  )
  def test_gdal_subdataset_get_filename(
      self, filename, path_component, subdataset_component
  ):
    # Replace data/netcdf with the full path
    if filename:
      filename = filename.replace(
          'data/netcdf/', f'{gdrivers_util.GetTestFilePath(DRIVER)}/'
      )
      path_component = path_component.replace(
          'data/netcdf/', f'{gdrivers_util.GetTestFilePath(DRIVER)}/'
      )

    info = gdal.GetSubdatasetInfo(filename)
    if not filename:
      self.assertIsNone(info)
    else:
      self.assertEqual(info.GetPathComponent(), path_component)
      self.assertEqual(info.GetSubdatasetComponent(), subdataset_component)

  @parameterized.named_parameters(
      (
          '1',
          'NETCDF:"data/netcdf/SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc":/navigation_data/longitude',
      ),
      (
          '2',
          'NETCDF:data/netcdf/SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc:/navigation_data/longitude',
      ),
      (
          '3',
          r'NETCDF:"C:\SNPP_VIIRS.20230406T024200.L2.OC.NRT.nc":/navigation_data/longitude',
      ),
      ('4', ''),
  )
  def test_gdal_subdataset_modify_filename(self, filename):
    # Replace data/netcdf with the full path
    if filename:
      filename = filename.replace(
          'data/netcdf/', f'{gdrivers_util.GetTestFilePath(DRIVER)}/'
      )

    info = gdal.GetSubdatasetInfo(filename)
    if not filename:
      self.assertIsNone(info)
    else:
      self.assertEqual(
          info.ModifyPathComponent('"/path/to.nc"'),
          'NETCDF:"/path/to.nc":/navigation_data/longitude',
      )
      if 'NETCDF:"' in filename:
        self.assertEqual(
            info.ModifyPathComponent('/path/to.nc'),
            'NETCDF:"/path/to.nc":/navigation_data/longitude',
        )
      else:
        self.assertEqual(
            info.ModifyPathComponent('/path/to.nc'),
            'NETCDF:/path/to.nc:/navigation_data/longitude',
        )

  def test_gdal_subdataset_bogus(self):
    # These should not crash.
    string = 'NetCDF:a:c'
    for length in range(len(string)):
      self.assertIsNone(gdal.GetSubdatasetInfo(string[:length]))

  def test_band_names_creation_option(self):
    gdal.UseExceptions()
    tmp_path = self.create_tempdir()
    fname = os.path.join(tmp_path.full_path, 'twobands.nc')

    # 1 band, 2 names
    with self.assertRaisesRegex(Exception, 'but 2 names provided'):
      gdal.GetDriverByName('NetCDF').Create(
          fname, 1, 1, 1, options=['BAND_NAMES=t2m,prate']
      )

    # 2 bands, 2 names
    with gdal.GetDriverByName('NetCDF').Create(
        fname, 1, 1, 2, options=['BAND_NAMES=t2m,prate']
    ):
      pass

    with gdal.Open(fname) as ds:
      sds_names = [sds[0] for sds in ds.GetSubDatasets()]

      self.assertEqual(
          gdal.GetSubdatasetInfo(sds_names[0]).GetSubdatasetComponent(), 't2m'
      )
      self.assertEqual(
          gdal.GetSubdatasetInfo(sds_names[1]).GetSubdatasetComponent(), 'prate'
      )

  def test_band_names_creation_option_createcopy(self):
    gdal.UseExceptions()
    tmp_path = self.create_tempdir()
    fname = os.path.join(tmp_path.full_path, 'out.nc')

    # 1 band, 2 names
    with self.assertRaisesRegex(Exception, 'but 2 names provided'):
      src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)
      gdal.GetDriverByName('NetCDF').CreateCopy(
          fname, src_ds, options=['BAND_NAMES=t2m,prate']
      )

    # 2 bands, 2 names
    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1, 2)
    with gdal.GetDriverByName('NetCDF').CreateCopy(
        fname, src_ds, options=['BAND_NAMES=t2m,prate']
    ):
      pass

    with gdal.Open(fname) as ds:
      sds_names = [sds[0] for sds in ds.GetSubDatasets()]

      self.assertEqual(
          gdal.GetSubdatasetInfo(sds_names[0]).GetSubdatasetComponent(), 't2m'
      )
      self.assertEqual(
          gdal.GetSubdatasetInfo(sds_names[1]).GetSubdatasetComponent(), 'prate'
      )

  def test_netcdf_create_metadata_with_equal_sign(self):
    gdal.UseExceptions()
    tmp_path = self.create_tempdir()
    fname = os.path.join(
        tmp_path.full_path, 'test_netcdf_create_metadata_with_equal_sign.nc'
    )

    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)
    value = 'x' * 1000 + '=y'
    src_ds.SetMetadataItem('my_var#long_name', value)
    src_ds.GetRasterBand(1).SetMetadataItem('NETCDF_VARNAME', 'my_var')

    gdal.Translate(fname, src_ds)

    ds = gdal.Open(fname)
    self.assertEqual(ds.GetRasterBand(1).GetMetadataItem('long_name'), value)

  # Test force opening a HDF5 file with netCDF driver
  # TODO: b/430052067 - This doesn't work with the HDF5 prefix.
  def test_netcdf_force_opening_hdf5_file(self):
    filepath = gdrivers_util.GetTestFilePath('hdf5/groups.h5')
    ds = gdal.OpenEx(filepath, allowed_drivers=['netCDF'])
    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetDriver().GetDescription(), 'netCDF')

    subdataset_name = ds.GetSubDatasets()[0][0]
    self.assertTrue(subdataset_name.startswith('NETCDF:'))
    self.assertIn(':/MyGroup/dset1', subdataset_name)

    ds_sub = gdal.OpenEx(subdataset_name, allowed_drivers=['netCDF'])
    self.assertIsNotNone(ds_sub)

    # To open the subdataset, you need to use the HDF5 driver prefix
    # and the HDF5 subdataset syntax (HDF5:"<file>"://<subdataset>).
    parts = subdataset_name.split(':', 2)
    hdf5_subdataset_name = f'HDF5:{parts[1]}:/{parts[2]}'
    ds_sub_hdf5 = gdal.Open(hdf5_subdataset_name)
    self.assertIsNotNone(ds_sub_hdf5)
    self.assertEqual(ds_sub_hdf5.GetDriver().ShortName, 'HDF5Image')

  # Test force opening, but provided file is still not recognized (for good
  # reasons)
  def test_netcdf_force_opening_no_match(self):
    filepath = gdrivers_util.GetTestFilePath('gtiff/byte.tif')
    drv = gdal.IdentifyDriverEx(filepath, allowed_drivers=['netCDF'])
    self.assertIsNone(drv)

  def test_netcdf_extra_dim_no_georef(self):
    tmp_path = self.create_tempdir()
    fname = os.path.join(tmp_path.full_path, 'out.nc')

    src_ds = gdal.Translate(
        '',
        gdrivers_util.GetTestFilePath(
            '../../gcore/testdata/stefan_full_rgba.tif'
        ),
        format='MEM',
    )
    size_z = 4
    src_ds.SetMetadataItem('NETCDF_DIM_EXTRA', '{Z}')
    src_ds.SetMetadataItem('NETCDF_DIM_Z_DEF', f'{{{size_z},4}}')
    src_ds.SetMetadataItem('NETCDF_DIM_Z_VALUES', '{0,1,2,3}')
    src_ds.SetMetadataItem('Z#axis', 'Z')

    # Create netCDF file
    gdal.GetDriverByName('netCDF').CreateCopy(fname, src_ds)

    ds = gdal.Open(fname)
    self.assertEqual(ds.RasterCount, 4)
    self.assertEqual(ds.ReadRaster(), src_ds.ReadRaster())

  # Verify that we can generate an output that is byte-identical to the expected
  # golden file.
  # (might be risky depending on libopenjp2...)
  @parameterized.named_parameters(
      (
          '_byte_nc3_golden',
          '../../gcore/testdata/byte.tif',
          'byte_nc3_golden.nc',
          ['WRITE_GDAL_VERSION=NO', 'WRITE_GDAL_HISTORY=NO', 'FORMAT=NC'],
      ),
  )
  # I've that feeling that netCDF might be host endianness dependent...
  def test_netcdf_write_check_golden_file(
      self, src_basename, golden_basename, creation_options
  ):
    src_filename = gdrivers_util.GetTestFilePath(src_basename)
    golden_file = self.getTestFilePath(golden_basename)
    if sys.byteorder != 'little':
      self.skipTest('only supported on little-endian hosts')

    tmp_path = self.create_tempdir()
    out_filename = os.path.join(tmp_path.full_path, 'test.nc')
    with gdal.Open(src_filename) as src_ds:
      gdal.GetDriverByName('netCDF').CreateCopy(
          out_filename, src_ds, options=creation_options
      )
    self.assertEqual(
        os.stat(golden_file).st_size, os.stat(out_filename).st_size
    )
    self.assertEqual(
        open(golden_file, 'rb').read(), open(out_filename, 'rb').read()
    )

  # Test we identify a geolocation array for a variable that lacks a
  # "coordinates" attribute, but that has side "lon" and "lat" 2D variables
  # whose dimensions are the same as the last 2 ones of the variable of interest
  def test_netcdf_var_with_geoloc_array_but_no_coordinates_attr(self):
    filepath = self.getTestFilePath(
        'var_with_geoloc_array_but_no_coordinates_attr.nc'
    )
    ds = gdal.Open(f'NETCDF:{filepath}:NO2')
    got_md = ds.GetMetadata('GEOLOCATION')
    self.assertTrue(got_md)
    self.assertEqual(
        got_md['X_DATASET'],
        f'NETCDF:"{filepath}":lon',
    )
    self.assertEqual(
        got_md['Y_DATASET'],
        f'NETCDF:"{filepath}":lat',
    )

  def test_netcdf_var_extra_dim_unlimited(self):
    filename = 'extra_dim_unlimited.nc'
    filepath = self.getTestFilePath(filename)
    self.CheckOpen(filepath)

    self.assertEqual(
        self.src.GetMetadataItem('NETCDF_DIM_time_VALUES'), '{17927,17955}'  # pyrefly: ignore[missing-attribute]
    )

    with gdal.config_option('GDAL_NETCDF_REPORT_EXTRA_DIM_VALUES', 'YES'):
      self.CheckOpen(filepath)
      self.assertEqual(
          self.src.GetMetadataItem('NETCDF_DIM_time_VALUES'), '{17927,17955}'  # pyrefly: ignore[missing-attribute]
      )

    with gdal.config_option('GDAL_NETCDF_REPORT_EXTRA_DIM_VALUES', 'NO'):
      self.CheckOpen(filepath)
      self.assertIsNone(self.src.GetMetadataItem('NETCDF_DIM_time_VALUES'))  # pyrefly: ignore[missing-attribute]

  # test_netcdf_var_extra_dim_unlimited_network
  # Do not implement this test as vsicurl is not available in google3.

  def test_netcdf_LIST_ALL_ARRAYS(self):
    filepath = self.getTestFilePath('byte.nc')

    ds = gdal.OpenEx(filepath, open_options=['LIST_ALL_ARRAYS=YES'])
    subdatasets = ds.GetSubDatasets()
    self.assertIn('/byte.nc":x', subdatasets[0][0])
    self.assertEqual(
        subdatasets[0][1],
        '[20] projection_x_coordinate (64-bit floating-point)',
    )

    self.assertIn('/byte.nc":y', subdatasets[1][0])
    self.assertEqual(
        subdatasets[1][1],
        '[20] projection_y_coordinate (64-bit floating-point)',
    )

    self.assertIn('byte.nc":Band1', subdatasets[2][0])
    self.assertEqual(subdatasets[2][1], '[20x20] Band1 (8-bit integer)')

  def test_netcdf_LIST_ALL_ARRAYS_on_dataset_without_2D_arrays(self):
    tmp_path = self.create_tempdir()
    gdal.MultiDimTranslate(
        os.path.join(tmp_path.full_path, 'out.nc'),
        self.getTestFilePath('byte.nc'),
        arraySpecs=['x'],
    )

    ds = gdal.OpenEx(
        os.path.join(tmp_path.full_path, 'out.nc'),
        open_options=['LIST_ALL_ARRAYS=YES'],
    )
    self.assertLen(ds.GetSubDatasets(), 1)

  # Test use of GeoTransform attribute to avoid precision loss
  # https://github.com/OSGeo/gdal/issues/11993
  def test_netcdf_geotransform_preserved_createcopy(self):
    src = gdal.GetDriverByName('MEM').Create('', 3600, 3600)
    src.SetProjection('EPSG:4326')
    res = 1.0 / 3600
    src.SetGeoTransform((25 - res / 2, res, 0, 80 + res / 2, 0, -res))

    tmp_path = self.create_tempdir()
    dst = gdal.GetDriverByName('netCDF').CreateCopy(
        os.path.join(tmp_path.full_path, 'test.nc'), src
    )

    self.assertEqual(dst.GetGeoTransform(), src.GetGeoTransform())

  def test_netcdf_read_rotated_pole_without_geogcrs_def(self):
    ds = gdal.Open(self.getTestFilePath('rotated_pole_without_geogcrs_def.nc'))
    srs = ds.GetSpatialRef()
    self.assertTrue(srs.IsDerivedGeographic() or srs.IsProjected())
    self.assertIterAlmostEqual(
        ds.GetGeoTransform(), [144.0, 0.1, 0.0, -27.9, 0.0, -0.1]
    )

  def test_netcdf_open_fake_PACE_OCI(self):
    ds = gdal.Open(self.getTestFilePath('fake_PACE_OCI.nc'))
    self.assertEqual(ds.RasterCount, 4)
    self.assertEqual(ds.RasterXSize, 3)
    self.assertEqual(ds.RasterYSize, 2)

  def test_netcdf_open_y_x_other_dim_thanks_to_geolocation(self):
    ds = gdal.Open(
        self.getTestFilePath('y_x_other_dim_thanks_to_geolocation.nc')
    )
    self.assertEqual(ds.RasterCount, 4)
    self.assertEqual(ds.RasterXSize, 3)
    self.assertEqual(ds.RasterYSize, 2)

  # Cf https://github.com/OSGeo/gdal/issues/12865
  def test_netcdf_open_bad_x_y_actual_range(self):
    ds = gdal.Open(self.getTestFilePath('bad_x_y_actual_range.nc'))
    self.assertIterAlmostEqual(
        ds.GetGeoTransform(), [440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0]
    )

  # TODO: b/430052067 - Check for more missing upstream tests.


if __name__ == '__main__':
  unittest.main()
