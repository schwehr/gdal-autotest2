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

"""Support for the gdal raster driver tests.

Provides tools to simplify testing a driver, which drivers are
available, and where to find test files.

Rewrite of GDALTest class:

https://github.com/OSGeo/gdal/blob/master/autotest/pymod/gdaltest.py
"""

from collections.abc import Iterable
import copy
import json
import optparse  # pylint: disable=deprecated-module
import os
import pathlib
from typing import Any
import unittest

from absl import flags
from absl import logging
from osgeo import gdal
from osgeo import osr

from google3.third_party.gdal.autotest2.python import gdaltest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util

FLAGS = flags.FLAGS

drivers = [
    gdal.GetDriver(i).ShortName.lower() for i in range(gdal.GetDriverCount())
]

AAIGRID_DRIVER = 'aaigrid'
ACE2_DRIVER = 'ace2'
ADRG_DRIVER = 'adrg'
AIG_DRIVER = 'aig'
AIRSAR_DRIVER = 'airsar'
ARG_DRIVER = 'arg'
BAG_DRIVER = 'bag'
BIGGIF_DRIVER = 'biggif'
BLX_DRIVER = 'blx'
BMP_DRIVER = 'bmp'
BSB_DRIVER = 'bsb'
BT_DRIVER = 'bt'
CEOS_DRIVER = 'ceos'
COASP_DRIVER = 'coasp'
COG_DRIVER = 'cog'
COSAR_DRIVER = 'cosar'
CPG_DRIVER = 'cpg'
CTABLE2_DRIVER = 'ctable2'
CTG_DRIVER = 'ctg'
DIMAP_DRIVER = 'dimap'
DIPEX_DRIVER = 'dipex'
DOQ1_DRIVER = 'doq1'
DOQ2_DRIVER = 'doq2'
DTED_DRIVER = 'dted'
E00GRID_DRIVER = 'e00grid'
ECRGTOC_DRIVER = 'ecrgtoc'
ECW_DRIVER = 'ecw'
EHDR_DRIVER = 'ehdr'
EIR_DRIVER = 'eir'
ELAS_DRIVER = 'elas'
ENVI_DRIVER = 'envi'
ERS_DRIVER = 'ers'
ESAT_DRIVER = 'esat'
FAST_DRIVER = 'fast'
FIT_DRIVER = 'fit'
FITS_DRIVER = 'fits'
FUJIBAS_DRIVER = 'fujibas'
GENBIN_DRIVER = 'genbin'
GFF_DRIVER = 'gff'
GIF_DRIVER = 'gif'
GMT_DRIVER = 'gmt'
GPKG_DRIVER = 'gpkg'  # Both raster and vector.
GRASS_DRIVER = 'grass'
GRASSASCIIGRID_DRIVER = 'grassasciigrid'
GRIB_DRIVER = 'grib'
GS7BG_DRIVER = 'gs7bg'
GSAG_DRIVER = 'gsag'
GSBG_DRIVER = 'gsbg'
GSC_DRIVER = 'gsc'
GTIFF_DRIVER = 'gtiff'
GTX_DRIVER = 'gtx'
GXF_DRIVER = 'gxf'
HDF4_DRIVER = 'hdf4'
HDF5_DRIVER = 'hdf5'
HDF4IMAGE_DRIVER = 'hdf4image'
HDF5IMAGE_DRIVER = 'hdf5image'
HF2_DRIVER = 'hf2'
HFA_DRIVER = 'hfa'
HTTP_DRIVER = 'http'
IDA_DRIVER = 'ida'
ILWIS_DRIVER = 'ilwis'
INGR_DRIVER = 'ingr'
IRIS_DRIVER = 'iris'
ISIS2_DRIVER = 'isis2'
ISIS3_DRIVER = 'isis3'
JAXAPALSAR_DRIVER = 'jaxapalsar'
JDEM_DRIVER = 'jdem'
JP2ECW_DRIVER = 'jp2ecw'
JP2KAK_DRIVER = 'jp2kak'
JPEG2000_DRIVER = 'jpeg2000'
JP2MRSID_DRIVER = 'jp2mrsid'
JP2OPENJPEG_DRIVER = 'jp2openjpeg'
JPEG_DRIVER = 'jpeg'
JPEGXL_DRIVER = 'jpegxl'
JPIPKAK_DRIVER = 'jpipkak'
KMLSUPEROVERLAY_DRIVER = 'kmlsuperoverlay'
KRO_DRIVER = 'kro'
L1B_DRIVER = 'l1b'
LAN_DRIVER = 'lan'
LCP_DRIVER = 'lcp'
LEVELLER_DRIVER = 'leveller'
LOSLAS_DRIVER = 'loslas'
MAP_DRIVER = 'map'
MBTILES_DRIVER = 'mbtiles'
MEM_DRIVER = 'mem'
MFF_DRIVER = 'mff'
MFF2_DRIVER = 'mff2'
MG4LIDAR_DRIVER = 'mg4lidar'
MRSID_DRIVER = 'mrsid'
MSGN_DRIVER = 'msgn'
NDF_DRIVER = 'ndf'
NETCDF_DRIVER = 'netcdf'
NGSGEOID_DRIVER = 'ngsgeoid'
NITF_DRIVER = 'nitf'
NTV2_DRIVER = 'ntv2'
NWT_GRC_DRIVER = 'nwt_grc'
NWT_GRD_DRIVER = 'nwt_grd'
OZI_DRIVER = 'ozi'
PAUX_DRIVER = 'paux'
PCIDSK_DRIVER = 'pcidsk'
PCRASTER_DRIVER = 'pcraster'
PDF_DRIVER = 'pdf'
PDS_DRIVER = 'pds'
PNG_DRIVER = 'png'
PNM_DRIVER = 'pnm'
POSTGISRASTER_DRIVER = 'postgisraster'
R_DRIVER = 'r'
RASTERLITE_DRIVER = 'rasterlite'
RIK_DRIVER = 'rik'
RMF_DRIVER = 'rmf'
RPFTOC_DRIVER = 'rpftoc'
RS2_DRIVER = 'rs2'
RST_DRIVER = 'rst'
SAGA_DRIVER = 'saga'
SAR_CEOS_DRIVER = 'sar_ceos'
SDTS_DRIVER = 'sdts'
SGI_DRIVER = 'sgi'
SNODAS_DRIVER = 'snodas'
SRP_DRIVER = 'srp'
SRTMHGT_DRIVER = 'srtmhgt'
TERRAGEN_DRIVER = 'terragen'
TIL_DRIVER = 'til'
TSX_DRIVER = 'tsx'
USGSDEM_DRIVER = 'usgsdem'
VRT_DRIVER = 'vrt'
WCS_DRIVER = 'wcs'
WEBP_DRIVER = 'webp'
WMS_DRIVER = 'wms'
XPM_DRIVER = 'xpm'
XYZ_DRIVER = 'xyz'
ZMAP_DRIVER = 'zmap'
ZARR_DRIVER = 'zarr'

# A string copy of byte.tif so that tests do not need to depend on all of the
# tiff data to get a simple tiff for basic tests.
TIFF_BYTE_FILE = (
    b'\x49\x49\x2a\x00\x98\x01\x00\x00\x6b\x7b\x84\x73\x84\x84\x8c\x84\x84'
    b'\x84\x6b\x84\x6b\x84\x84\x6b\x7b\x73\x9c\x94\x73\x84\x6b\x7b\x94\x73'
    b'\xa5\x73\x8c\x6b\x7b\x7b\x63\x84\x7b\x84\x84\x84\x63\x9c\x73\x84\x8c'
    b'\x84\x7b\x73\x8c\x6b\x8c\x73\x84\x7b\x6b\x84\x84\x73\x73\x6b\x73\x6b'
    b'\x94\x84\x7b\x7b\x73\x84\x84\x7b\x73\x7b\x73\x7b\x6b\x73\x94\x6b\x73'
    b'\x8c\x73\x84\x84\x9c\x84\x8c\x84\x84\x73\x73\x73\x7b\x94\x7b\xa5\x7b'
    b'\x84\x6b\x6b\x84\x9c\x7b\xbd\xad\xad\x94\x94\x73\x94\x7b\x6b\x84\x73'
    b'\x84\x9c\x63\x7b\x73\x84\x84\xce\x6b\xc5\xad\x94\x8c\x8c\x84\x63\x84'
    b'\x7b\x73\x8c\x84\x84\x63\x84\x7b\x84\xad\x7b\x73\x94\x7b\x94\x73\x94'
    b'\x7b\x8c\x7b\x6b\x73\x84\x73\x6b\x73\x63\x7b\x63\xb5\x63\x6b\x7b\x73'
    b'\x84\x73\x7b\x84\x73\x84\x84\x7b\x7b\x84\x63\x73\x63\x7b\x84\x73\x73'
    b'\x6b\x8c\x8c\x63\x8c\x63\x73\x7b\x6b\x84\x6b\x73\x6b\x73\x7b\x84\x7b'
    b'\x6b\x7b\x84\x84\x84\x84\x84\x7b\x63\x84\x7b\x6b\x94\x63\x73\x7b\x8c'
    b'\xad\x7b\x6b\x7b\x7b\x7b\x6b\x7b\x7b\x7b\x6b\x8c\x7b\x7b\x73\x73\x5a'
    b'\x6b\xad\x6b\x6b\x6b\x6b\x63\x84\x7b\x73\xad\x94\x63\x7b\x7b\x6b\x7b'
    b'\x63\x6b\xbd\xad\x6b\x73\x73\x6b\x63\x8c\x6b\xad\x8c\x94\x84\x84\x6b'
    b'\x7b\x63\x63\x73\x63\x84\x63\x8c\x73\x94\x7b\x63\x84\x7b\x94\x8c\x8c'
    b'\x6b\x8c\x5a\x6b\x73\x6b\x5a\x63\x7b\x73\x73\x73\x7b\x7b\x94\x73\x94'
    b'\x63\x84\xa5\x94\x9c\x7b\x6b\x6b\x6b\x73\x8c\x63\x73\x63\x63\x6b\x73'
    b'\x84\x73\x5a\x7b\x73\xbd\xad\x8c\x8c\xa5\x73\x84\x5a\x63\x73\x5a\x63'
    b'\x63\x6b\x63\x84\x63\x6b\x84\x84\x9c\xb5\x8c\xad\x7b\x84\x63\x73\x7b'
    b'\x4a\x73\x63\x7b\x8c\x9c\x84\xa5\x8c\x8c\x63\xad\xf7\xff\xce\x84\x6b'
    b'\x8c\x7b\x94\x84\xa5\xa5\x94\x8c\x84\x7b\x6b\x7b\x6b\x7b\xb5\xb5\x9c'
    b'\x94\x9c\x9c\x9c\xb5\x84\x94\x73\x84\x6b\x6b\x6b\x6b\x6b\x73\x63\x6b'
    b'\x0f\x00\x00\x01\x03\x00\x01\x00\x00\x00\x14\x00\x00\x00\x01\x01\x03'
    b'\x00\x01\x00\x00\x00\x14\x00\x00\x00\x02\x01\x03\x00\x01\x00\x00\x00'
    b'\x08\x00\x00\x00\x03\x01\x03\x00\x01\x00\x00\x00\x01\x00\x00\x00\x06'
    b'\x01\x03\x00\x01\x00\x00\x00\x01\x00\x00\x00\x11\x01\x04\x00\x01\x00'
    b'\x00\x00\x08\x00\x00\x00\x15\x01\x03\x00\x01\x00\x00\x00\x01\x00\x00'
    b'\x00\x16\x01\x03\x00\x01\x00\x00\x00\x14\x00\x00\x00\x17\x01\x04\x00'
    b'\x01\x00\x00\x00\x90\x01\x00\x00\x1c\x01\x03\x00\x01\x00\x00\x00\x01'
    b'\x00\x00\x00\x53\x01\x03\x00\x01\x00\x00\x00\x01\x00\x00\x00\x0e\x83'
    b'\x0c\x00\x03\x00\x00\x00\x52\x02\x00\x00\x82\x84\x0c\x00\x06\x00\x00'
    b'\x00\x6a\x02\x00\x00\xaf\x87\x03\x00\x18\x00\x00\x00\x9a\x02\x00\x00'
    b'\xb1\x87\x02\x00\x16\x00\x00\x00\xca\x02\x00\x00\x00\x00\x00\x00\x00'
    b'\x00\x00\x00\x00\x00\x4e\x40\x00\x00\x00\x00\x00\x00\x4e\x40\x00\x00'
    b'\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00'
    b'\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00'
    b'\x40\xe6\x1a\x41\x00\x00\x00\x00\xcc\x9e\x4c\x41\x00\x00\x00\x00\x00'
    b'\x00\x00\x00\x01\x00\x01\x00\x00\x00\x05\x00\x00\x04\x00\x00\x01\x00'
    b'\x01\x00\x01\x04\x00\x00\x01\x00\x01\x00\x02\x04\xb1\x87\x15\x00\x00'
    b'\x00\x00\x0c\x00\x00\x01\x00\x57\x68\x04\x0c\x00\x00\x01\x00\x29\x23'
    b'\x4e\x41\x44\x32\x37\x20\x2f\x20\x55\x54\x4d\x20\x7a\x6f\x6e\x65\x20'
    b'\x31\x31\x4e\x7c\x00'
)


def SkipIfDriverMissing(driver_name: str):
  """Decorator that only runs a test if a required driver is found.

  Args:
    driver_name: Lower case short name of a driver.  e.g. 'dted'.

  Returns:
    A pass through function if the test should be run or the unittest skip
    function if the test or TestCase should not be run.
  """

  def _IdReturn(obj):
    return obj

  debug = gdal.GetConfigOption('CPL_DEBUG')
  if driver_name not in drivers:
    if debug:
      logging.info('Debug: Skipping test.  Driver not found: %s', driver_name)
    return unittest.case.skip(
        'Skipping "%s" driver dependent test.' % driver_name
    )
  if debug:
    logging.info('Debug: Running test.  Found driver: %s', driver_name)
  return _IdReturn


def GetTestFilePath(filename: str) -> str:
  return os.path.join(
      FLAGS.test_srcdir,
      'google3/third_party/gdal/autotest2/python/gdrivers/testdata',
      filename,
  )


def CreateParser() -> optparse.OptionParser:
  """Returns a new optional parser."""
  parser = optparse.OptionParser()
  parser.add_option(
      '-t',
      '--temp-dir',
      default=os.getcwd(),
      help='Where to put temporary files.',
      metavar='DIR',
  )
  parser.add_option(
      '-p',
      '--pam-dir',
      default=None,
      help=(
          'Where to store the .aux.xml files created '
          'by the persistent auxiliary metadata system.  '
          'Defaults to temp-directory/pam.'
      ),
      metavar='DIR',
  )
  parser.add_option(
      '-v',
      '--verbose',
      default=False,
      action='store_true',
      help='Put the unittest run into verbose mode.',
  )
  return parser


class TempFiles:
  """A class to manage temporary files."""

  def __init__(self):
    self.count = 0
    self.tmp_dir = None

  def TempFile(self, basename, ext=''):
    if not self.tmp_dir:
      self.tmp_dir = gdal.GetConfigOption('TMPDIR')
      if not self.tmp_dir:
        logging.fatal('Do not have a tmp_dir!!!')
    filepath = os.path.join(self.tmp_dir, basename + '%03d' % self.count + ext)
    self.count += 1
    return filepath


_temp_files = TempFiles()


class DriverTestCase(gdaltest.TestCase):
  """Checks the basic functioning of a single raster driver.

  Assumes that only one driver is registered for the file type.

  CheckOpen has a critical side effect that it puts the open data
  source in the src attribute.  Checks below CheckOpen in this class
  assume that self.src is the original open file.
  """

  # Allows the results of CreateCopy to be used in follow on testing.
  driver: gdal.Driver
  driver_name: str
  dst_file: str | None
  filepath: str
  ext: str
  src: gdal.Dataset | None

  def setUp(self, driver_name: str, ext: str) -> None:  # pyrefly: ignore[bad-override]
    super().setUp()

    gcore_util.SetupTestEnv()

    assert driver_name
    self.driver_name = driver_name.lower()
    self.driver = gdal.GetDriverByName(driver_name)
    assert self.driver
    self.ext = ext
    # Start with a clean slate.
    gdal.ErrorReset()

    self.dest_file = None

  def assertBandAlmostEqual(self, band_result, band_expect, delta=1.75):
    band_result = copy.deepcopy(band_result)
    band_expect = copy.deepcopy(band_expect)

    for key in [
        'mean',
        'stdDev',
        'minimum',
        'maximum',
        'computedMin',
        'computedMax',
    ]:
      if (
          key in band_result
          and key in band_expect
          and band_result[key] is not None
          and band_expect[key] is not None
      ):
        self.assertAlmostEqual(
            band_result.pop(key),
            band_expect.pop(key),
            delta=delta,
            msg=f'Band attr {key} differs',
        )
      elif (
          key in band_result
          and key in band_expect
          and band_result[key] is None
          and band_expect[key] is None
      ):
        band_result.pop(key)
        band_expect.pop(key)

    if (
        'metadata' in band_result
        and band_result['metadata']
        and '' in band_result['metadata']
        and 'metadata' in band_expect
        and band_expect['metadata']
        and '' in band_expect['metadata']
    ):
      for key in [
          'STATISTICS_MEAN',
          'STATISTICS_STDDEV',
          'STATISTICS_MINIMUM',
          'STATISTICS_MAXIMUM',
          'STATISTICS_VALID_PERCENT',
      ]:
        if (
            key in band_result['metadata']['']
            and key in band_expect['metadata']['']
        ):
          try:
            r_val = band_result['metadata'][''][key]
            e_val = band_expect['metadata'][''][key]
            r = float(r_val)
            e = float(e_val)
            self.assertAlmostEqual(
                r, e, delta=delta, msg=f'Metadata {key} differs'
            )
            band_result['metadata'][''].pop(key)
            band_expect['metadata'][''].pop(key)
          except (ValueError, TypeError):
            pass  # If not a float, will be compared by assertEqual below.
    self.assertEqual(band_result, band_expect)

  def assertStacAlmostEqual(
      self,
      stac_result: dict[str, Any],
      stac_expect: dict[str, Any],
      delta: float = 0.05,
  ) -> None:
    """Asserts that two STAC dicts are almost equal.

    Allows for floating-point tolerance in raster band statistics (e.g. the
    0.045 stddev difference on float16.jxl between the x86_64 SSE/AVX
    ComputeStatistics() path from cl/831333864 and the scalar path on Arm).

    Args:
      stac_result: Result STAC dictionary.
      stac_expect: Expected STAC dictionary.
      delta: Allowable tolerance for numeric stats.
    """
    stac_result = copy.deepcopy(stac_result)
    stac_expect = copy.deepcopy(stac_expect)

    if (
        'raster:bands' in stac_result
        and 'raster:bands' in stac_expect
        and isinstance(stac_result['raster:bands'], list)
        and isinstance(stac_expect['raster:bands'], list)
    ):
      r_bands = stac_result['raster:bands']
      e_bands = stac_expect['raster:bands']
      self.assertEqual(
          len(r_bands), len(e_bands), 'STAC raster:bands count differs'
      )
      for r_band, e_band in zip(r_bands, e_bands):
        if (
            isinstance(r_band, dict)
            and isinstance(e_band, dict)
            and 'stats' in r_band
            and 'stats' in e_band
            and isinstance(r_band['stats'], dict)
            and isinstance(e_band['stats'], dict)
        ):
          r_stats = r_band['stats']
          e_stats = e_band['stats']
          for key in ['mean', 'stddev', 'minimum', 'maximum', 'valid_percent']:
            if (
                key in r_stats
                and key in e_stats
                and r_stats[key] is not None
                and e_stats[key] is not None
            ):
              self.assertAlmostEqual(
                  r_stats.pop(key),
                  e_stats.pop(key),
                  delta=delta,
                  msg=f'STAC raster:bands stat {key} differs',
              )
            elif (
                key in r_stats
                and key in e_stats
                and r_stats[key] is None
                and e_stats[key] is None
            ):
              r_stats.pop(key)
              e_stats.pop(key)

    self.assertEqual(stac_result, stac_expect)

  def assertIterAlmostEqual(
      self,
      first: Iterable[Any],
      second: Iterable[Any],
      places: int | None = None,
      delta: float | None = None,
  ) -> None:
    """Asserts that two iterables are pointwise almost equal."""
    first_list = list(first)
    second_list = list(second)
    self.assertEqual(
        len(first_list),
        len(second_list),
        msg=f"{first_list} and {second_list} don't have the same length",
    )
    for index, (x, y) in enumerate(zip(first_list, second_list)):
      self.assertAlmostEqual(  # pyrefly: ignore[no-matching-overload]
          x,
          y,
          places=places,
          msg=f'{first_list} and {second_list} differ at index {index}',
          delta=delta,
      )

  def CheckBandColorInterpretationsEqual(
      self, first: Any, second: Any, raster_count: int
  ) -> None:
    first_color_interpretations = [
        first.GetRasterBand(i + 1).GetRasterColorInterpretation()
        for i in range(raster_count)
    ]
    second_color_interpretations = [
        second.GetRasterBand(i + 1).GetRasterColorInterpretation()
        for i in range(raster_count)
    ]

    self.assertEqual(first_color_interpretations, second_color_interpretations)

  def CheckDriver(self) -> None:
    self.assertEqual(self.driver_name, self.driver.ShortName.lower())
    if self.driver is None:
      self.driver = gdal.GetDriverByName(self.driver_name)
      if self.driver is None:
        self.fail(f'{self.driver_name} driver not found!')

  def CheckOpen(self, filepath: str, check_driver: bool|str = True) -> None:
    """Open the test file and keep it open as self.src.

    Args:
      filepath: str, Path to a file to open with GDAL.
      check_driver: If True, make sure that the file opened with the default
        driver for this test.  If it is a str, then check that the driver used
        matches the string.  If False, then do not check the driver.
    """
    if filepath.startswith(os.path.sep) and not filepath.startswith('/vsi'):
      exists = os.path.exists(filepath) or os.path.isdir(filepath)
      self.assertTrue(exists, 'Does not exist: ' + filepath)
    self.src = gdal.Open(filepath, gdal.GA_ReadOnly)
    self.assertTrue(
        self.src, f'{self.driver_name} driver unable to open {filepath}'
    )
    if check_driver:
      driver_name = self.src.GetDriver().ShortName.lower()
      if isinstance(check_driver, str):
        self.assertEqual(check_driver, driver_name)
      else:
        self.assertEqual(self.driver_name, driver_name)
    self.filepath = filepath

  def CheckGeoTransform(self, gt_expected, gt_delta=None) -> None:
    assert self.src is not None
    src: gdal.Dataset = self.src
    gt = src.GetGeoTransform()
    if not gt and not gt_expected:
      return
    self.assertLen(gt_expected, 6)
    gt_delta = gt_delta or ((abs(gt_expected[1]) + abs(gt_expected[2])) / 100.0)
    for idx in range(6):
      self.assertAlmostEqual(gt[idx], gt_expected[idx], delta=gt_delta)

  def CheckProjection(self, prj_expected) -> None:
    src: gdal.Dataset = self.src  # pyrefly: ignore[bad-assignment]
    assert src is not None
    prj = src.GetProjection()
    if not prj and not prj_expected:
      return
    src_osr = osr.SpatialReference(wkt=prj)
    prj2 = osr.SpatialReference()
    prj2.SetFromUserInput(prj_expected)
    self.assertIsSame(src_osr, prj2)

  def CheckShape(self, width: int, height: int, num_bands: int) -> None:
    self.assertEqual(width, self.src.RasterXSize)  # pyrefly: ignore[missing-attribute]
    self.assertEqual(height, self.src.RasterYSize)  # pyrefly: ignore[missing-attribute]
    self.assertEqual(num_bands, self.src.RasterCount)  # pyrefly: ignore[missing-attribute]

  def CheckBand(
      self,
      band_num: int,
      checksum: int,
      gdal_type: int | None = None,
      nodata: float | None = None,
      min_val: float | None = None,
      max_val: float | None = None,
  ) -> None:
    src: gdal.Dataset = self.src  # pyrefly: ignore[bad-assignment]
    assert src is not None
    band = src.GetRasterBand(band_num)
    self.assertEqual(band.Checksum(), checksum)
    if gdal_type is not None:
      self.assertEqual(gdal_type, band.DataType)
    if nodata is not None:
      self.assertEqual(nodata, band.GetNoDataValue())
    if min_val is not None or max_val is not None:
      stats = band.GetStatistics(False, True)
      if min_val is not None:
        self.assertAlmostEqual(min_val, stats[0])
      if max_val is not None:
        self.assertAlmostEqual(max_val, stats[1])

  def CheckBandSubRegion(
      self,
      band_num: int,
      checksum: int,
      xoff: int,
      yoff: int,
      xsize: int,
      ysize: int,
  ):
    src: gdal.Dataset = self.src  # pyrefly: ignore[bad-assignment]
    assert src is not None
    band = src.GetRasterBand(band_num)
    self.assertEqual(checksum, band.Checksum(xoff, yoff, xsize, ysize))

  def CheckSetUnitType(self) -> None:
    """Check that the SetUnitType() and GetUnitType() methods work."""
    src: gdal.Dataset = self.src  # pyrefly: ignore[bad-assignment]
    self.assertIsNotNone(src)
    xsize: int = src.RasterXSize
    ysize: int = src.RasterYSize

    src_band = src.GetRasterBand(1)
    datatype: int = src_band.DataType

    temp_file = self.create_tempfile('check_set_unit_type' + self.ext)
    filepath = temp_file.full_path

    with self.driver.Create(filepath, xsize, ysize, 1, datatype) as ds:
      self.assertIsNotNone(ds)

      unit = 'mg/m3'
      ret = ds.GetRasterBand(1).SetUnitType(unit)
      self.assertEqual(ret, gdal.CE_None, 'Failed to set unit type.')

    # Close and reopen to ensure the unit type is persisted.
    ds = gdal.Open(filepath)
    self.assertIsNotNone(ds)

  def CheckSetGeoTransform(self) -> None:
    """Check that SetGeoTransform() works."""
    self.CheckDriver()

    src = self.src
    self.assertIsNotNone(src)

    xsize = src.RasterXSize
    ysize = src.RasterYSize

    new_filename = self.create_tempfile(
        os.path.basename(self.filepath) + '.tst'
    ).full_path

    dt = src.GetRasterBand(1).DataType
    create_options = []
    if hasattr(self, 'options'):
      create_options = self.options
    with self.driver.Create(
        new_filename, xsize, ysize, 1, dt, options=create_options
    ) as new_ds:
      self.assertIsNotNone(new_ds)

      gt = (123.0, 1.18, 0.0, 456.0, 0.0, -1.18)
      self.assertEqual(
          new_ds.SetGeoTransform(gt),
          gdal.CE_None,
      )

    with gdal.Open(new_filename) as new_ds:
      self.assertIsNotNone(new_ds)

      new_gt = new_ds.GetGeoTransform()
      self.assertIterAlmostEqual(gt, new_gt, delta=1e-8)

    if gdal.GetConfigOption('CPL_DEBUG', 'OFF') != 'ON':
      self.driver.Delete(new_filename)

  def CheckSetProjection(
      self, prj: str | None = None, expected_prj: str | None = None
  ) -> None:
    """Check that SetProjection() works."""
    self.CheckDriver()

    src = self.src
    self.assertIsNotNone(src)

    xsize = src.RasterXSize
    ysize = src.RasterYSize

    new_filename = self.create_tempfile(
        os.path.basename(self.filepath) + '.tst'
    ).full_path

    dt = src.GetRasterBand(1).DataType
    create_options = []
    if hasattr(self, 'options'):
      create_options = self.options
    with self.driver.Create(
        new_filename, xsize, ysize, 1, dt, options=create_options
    ) as new_ds:
      self.assertIsNotNone(new_ds)

      gt = (123.0, 1.18, 0.0, 456.0, 0.0, -1.18)
      if prj is None:
        # This is a challenging SRS since it has non-meter linear units.
        prj = (
            'PROJCS["NAD83 / Ohio South",GEOGCS["NAD83",DATUM['
            '"North_American_Datum_1983",SPHEROID["GRS 1980",6378137,'
            '298.257222101,AUTHORITY["EPSG","7019"]],AUTHORITY["EPSG",'
            '"6269"]],PRIMEM["Greenwich",0,AUTHORITY["EPSG","8901"]],UNIT['
            '"degree",0.01745329251994328,AUTHORITY["EPSG","9122"]],AUTHORITY['
            '"EPSG","4269"]],PROJECTION["Lambert_Conformal_Conic_2SP"],'
            'PARAMETER["standard_parallel_1",40.03333333333333],PARAMETER['
            '"standard_parallel_2",38.73333333333333],PARAMETER['
            '"latitude_of_origin",38],PARAMETER["central_meridian",-82.5],'
            'PARAMETER["false_easting",1968500],PARAMETER["false_northing",0],'
            'UNIT["US survey foot",0.3048006096012192]]'
        )

      src_osr = osr.SpatialReference()
      src_osr.ImportFromWkt(prj)

      new_ds.SetGeoTransform(gt)
      self.assertEqual(
          new_ds.SetProjection(prj),
          gdal.CE_None,
      )

    with gdal.Open(new_filename) as new_ds:
      self.assertIsNotNone(new_ds)

      expected_osr = osr.SpatialReference()
      if expected_prj is None:
        expected_osr = src_osr
      else:
        expected_osr.ImportFromWkt(expected_prj)

      new_osr = osr.SpatialReference()
      new_osr.ImportFromWkt(new_ds.GetProjection())
      if not new_osr.IsSame(expected_osr):
        self.fail(
            'Did not get expected projection reference.\nGot:\n'
            f'{new_osr.ExportToPrettyWkt()}\nExpected:\n'
            f'{expected_osr.ExportToPrettyWkt()}'
        )

    if gdal.GetConfigOption('CPL_DEBUG', 'OFF') != 'ON':
      self.driver.Delete(new_filename)

  def CheckSetMetadata(self) -> None:
    """Check that SetMetadata() works."""
    self.CheckDriver()

    src = self.src
    self.assertIsNotNone(src)

    xsize = src.RasterXSize
    ysize = src.RasterYSize

    new_filename = self.create_tempfile(
        os.path.basename(self.filepath) + '.tst'
    ).full_path

    dt = src.GetRasterBand(1).DataType
    create_options = []
    if hasattr(self, 'options'):
      create_options = self.options
    with self.driver.Create(
        new_filename, xsize, ysize, 1, dt, options=create_options
    ) as new_ds:
      self.assertIsNotNone(new_ds)

      metadata = {'TEST_KEY': 'TestValue'}
      self.assertEqual(
          new_ds.SetMetadata(metadata), gdal.CE_None
      )

    with gdal.Open(new_filename) as new_ds:
      self.assertIsNotNone(new_ds)

      md_dict = new_ds.GetMetadata()
      self.assertIn('TEST_KEY', md_dict)
      self.assertEqual(md_dict['TEST_KEY'], 'TestValue')

    if gdal.GetConfigOption('CPL_DEBUG', 'OFF') != 'ON':
      self.driver.Delete(new_filename)

  def CheckSetNoDataValue(self):
    self.CheckDriver()

    wrk_filename = self.filepath
    if hasattr(self, 'open_options'):
      src_ds = gdal.OpenEx(
          wrk_filename, gdal.OF_RASTER, open_options=self.open_options
      )
    else:
      src_ds = gdal.Open(wrk_filename, gdal.GA_ReadOnly)

    xsize = src_ds.RasterXSize
    ysize = src_ds.RasterYSize

    new_filename = os.path.join(
        self.create_tempdir().full_path,
        os.path.basename(self.filepath) + '.tst',
    )
    dt = src_ds.GetRasterBand(1).DataType
    create_options = []
    if hasattr(self, 'options'):
      create_options = self.options
    new_ds = self.driver.Create(
        new_filename,
        xsize,
        ysize,
        1,
        dt,
        options=create_options,
    )
    self.assertIsNotNone(new_ds)

    if dt == gdal.GDT_Int8:
      nodata = -11
    elif create_options is None or 'PIXELTYPE=SIGNEDBYTE' not in create_options:
      nodata = 130
    else:
      nodata = 11
    self.assertEqual(
        new_ds.GetRasterBand(1).SetNoDataValue(nodata),
        gdal.CE_None,
        'Failed to set NoData value.',
    )

    if gdal.GetConfigOption('CPL_DEBUG', 'OFF') != 'ON':
      self.driver.Delete(new_filename)

  def CheckCreate(self) -> None:
    src: gdal.Dataset = self.src  # pyrefly: ignore[bad-assignment]
    assert src is not None
    xsize: int = src.RasterXSize
    ysize: int = src.RasterYSize

    src_band = src.GetRasterBand(1)
    datatype: int = src_band.DataType

    img = src_band.ReadRaster(0, 0, xsize, ysize)
    minmax = src_band.ComputeRasterMinMax()
    checksum = src_band.Checksum()

    filepath = pathlib.Path(self.filepath)
    filename = filepath.stem + '_check_create.' + self.ext

    # The NETCDF driver does not support creation in /vsimem, so we create a
    # temporary file on disk instead.
    if self.driver_name == NETCDF_DRIVER:
      new_filepath = pathlib.Path(self.create_tempfile(filename).full_path)
    else:
      new_filepath = pathlib.Path('/vsimem/') / filename

    dataset = self.driver.Create(str(new_filepath), xsize, ysize, 1, datatype)
    self.assertIsNotNone(dataset)

    new_band = dataset.GetRasterBand(1)
    # TODO(schwehr): Capture exception with gdal.UseExceptions()
    new_band.WriteRaster(0, 0, xsize, ysize, img)

    self.assertEqual(checksum, new_band.Checksum())
    self.assertEqual(minmax, new_band.ComputeRasterMinMax())

    new_band = None  # pylint: disable=unused-variable
    dataset = None  # pylint: disable=unused-variable

    dataset = gdal.Open(str(new_filepath))
    new_band = dataset.GetRasterBand(1)
    self.assertEqual(checksum, new_band.Checksum())
    self.assertEqual(minmax, new_band.ComputeRasterMinMax())

    self.driver.Delete(str(new_filepath))

  # TODO(schwehr): Add assertCreateCopyInterrupt method.
  def CheckCreateCopy(
      self,
      check_checksums: bool = True,
      check_stats: bool = True,
      check_geotransform: bool = True,
      check_projection: bool = True,
      options: Any | None = None,
      strict: bool = True,
      vsimem: bool = False,
      remove_result: bool = False,
      checksums: list[int] | None = None,
      stats: list[tuple[float, float]] | None = None,
      metadata: dict[str, Any] | None = None,
  ) -> None:
    """Compare a copy to the currently open file.

    Args:
      check_checksums: Set to False to not check checksums.  Or a list of one
        checksum per band.
      check_stats: Compare band statistics if true.  Or a list of one (min, max)
        tuple per band.
      check_geotransform: Set to False to skip checking the geotransform.
      check_projection: Set to False to skip checking the projection.
      options: List of options to pass to CreateCopy.
      strict: Set to False to have the CreateCopy operation in loose mode.
      vsimem: If true, copy to memory.
      remove_result: If true, remove the copy when done.
      checksums: Optional list of checksums.  If left out, uses the checksums
        from the input file will be used.
      stats: Optional list of min/max tuples to compare for each band.  If left
        out, uses the stats from the input file.
      metadata: A dictionary of metadata fields to verify.

    Returns:
      Open gdal raster Dataset.
    """
    # TODO(schwehr): Complain if options is a str or unicode.
    # TODO(schwehr): Use gdal.GetConfigOption('TMPDIR') if available.
    src: gdal.Dataset = self.src  # pyrefly: ignore[bad-assignment]
    assert src is not None
    options = options or []
    basename = os.path.basename(src.GetFileList()[0])
    if vsimem:
      self.dst_file = os.path.join('/vsimem/', basename + self.ext)
    else:
      self.dst_file = _temp_files.TempFile(basename, self.ext)
    dst = self.driver.CreateCopy(
        self.dst_file, self.src, strict=strict, options=options
    )
    self.assertTrue(dst)
    self.assertEqual(dst.GetDriver().ShortName.lower(), self.driver_name)
    # TODO(schwehr): Pre-close tests.
    del dst  # Flush the file.

    self.dst = gdal.Open(self.dst_file)
    self.assertTrue(self.dst)
    self.assertEqual(self.dst.RasterCount, src.RasterCount)
    for band_num in range(1, self.dst.RasterCount + 1):
      src_band = src.GetRasterBand(band_num)
      dst_band = self.dst.GetRasterBand(band_num)
      if check_checksums:
        dst_checksum = dst_band.Checksum()
        if checksums:
          self.assertEqual(dst_checksum, checksums[band_num - 1])
        else:
          self.assertEqual(dst_checksum, src_band.Checksum())

        if check_stats:
          dst_stats = dst_band.ComputeRasterMinMax()
          if stats:
            self.assertEqual(dst_stats, stats[band_num - 1])
          else:
            self.assertEqual(dst_stats, src_band.ComputeRasterMinMax())

    if check_geotransform:
      self.CheckGeoTransform(self.dst.GetGeoTransform())
    if check_projection:
      self.CheckProjection(self.dst.GetProjection())

    if metadata:
      result_metadata = self.dst.GetMetadata()
      for key in metadata:
        self.assertEqual(metadata[key], result_metadata[key])

    if remove_result:
      self.dst = None
      self.driver.Delete(self.dst_file)

    return self.dst

  def CheckCreateCopySimple(self, data: Any) -> None:
    """Try to make a copy from vsimem to the format under test in vsimem.

    Args:
      data: Contents of the source tif file to write to vsimem.
    """
    filepath = '/vsimem/create_copy_simple.tif'

    with gcore_util.GdalUnlinkWhenDone(filepath):
      dst = gdal.VSIFOpenL(filepath, 'wb')
      gdal.VSIFWriteL(data, 1, len(data), dst)
      gdal.VSIFCloseL(dst)

      self.CheckOpen(filepath, check_driver=GTIFF_DRIVER)  # pytype: disable=wrong-arg-types
      self.CheckCreateCopy(vsimem=True, remove_result=True)

  def CheckInfo(self) -> None:
    """Use a golden json dump to see if the current read matches.

    May need addition work in the future to keep the checks from being brittle.

    Must call CheckOpen before using this.
    """
    # TODO(schwehr): Move the logic to loop over json files to here.
    # Encoding is required for HDF5 files that do not properly convert
    # binary values to strings.  e.g. GOES FDCC.
    with open(self.filepath + '.json', encoding='latin-1') as src:
      expect = json.loads(src.read())
    options = gdal.InfoOptions(
        format='json', computeMinMax=True, stats=True, computeChecksum=True
    )
    result = gdal.Info(self.src, options=options)
    # Save in case of failure.
    basename_json = os.path.basename(self.filepath) + '.json'
    MaybeWriteOutputFile(basename_json, json.dumps(result, indent=2))

    # Some drivers include the version number and a difference is okay as long
    # as the driverShortName is the same, it's okay.
    expect.pop('driverLongName')
    result.pop('driverLongName')

    description_expect = expect.pop('description')
    description_result = result.pop('description')
    self.assertEqual(os.path.basename(description_result), description_expect)

    files_expect = sorted([os.path.basename(f) for f in expect.pop('files')])
    files_result = sorted([os.path.basename(f) for f in result.pop('files')])
    self.assertEqual(
        len(files_result),
        len(files_expect),
        f'{files_result} versus {files_expect}',
    )
    for filepath_result, filepath_expect in zip(files_result, files_expect):
      self.assertEqual(filepath_result, filepath_expect)

    extent_expect_field = _GetExtentField(expect)
    extent_result_field = _GetExtentField(result)

    if extent_expect_field:
      self.assertEqual(extent_expect_field, extent_result_field, self.filepath)

      extent_expect = expect.pop(extent_expect_field)['coordinates'][0]
      extent_result = result.pop(extent_result_field)['coordinates'][0]

      self.assertEqual(len(extent_result), len(extent_expect))
      for a, b in zip(extent_result, extent_expect):
        self.assertAlmostEqual(a[0], b[0], places=2, msg=self.filepath)
    else:
      self.assertIsNone(extent_result_field, self.filepath)

    bands_expect = expect.pop('bands')
    bands_result = result.pop('bands')
    self.assertEqual(len(bands_result), len(bands_expect), self.filepath)
    for i, band_result in enumerate(bands_result):
      self.assertBandAlmostEqual(band_result, bands_expect[i])

    # TODO(schwehr): Refactor this block to be less quirky.
    srs_wkt_expect = expect.pop('coordinateSystem')['wkt']
    if srs_wkt_expect:
      srs_wkt_result = result.pop('coordinateSystem')['wkt']
      srs_expect = osr.SpatialReference(wkt=str(srs_wkt_expect))
      srs_result = osr.SpatialReference(wkt=str(srs_wkt_result))
      self.assertTrue(
          srs_expect.IsSame(srs_result),
          f'expected:\n{srs_expect}\n\nresult:\n{srs_result}',
      )
    else:
      srs_wkt_result = result.pop('coordinateSystem', {}).pop('wkt', None)
      self.assertFalse(srs_wkt_result)

    if 'SUBDATASETS' in result['metadata']:
      # Strip path from a subdataset.  e.g.
      # 'HDF5:"/tmp/foo/bar.nc"://Area' → 'HDF5:"bar.nc"://Area'
      names = [k for k in result['metadata']['SUBDATASETS'] if '_NAME' in k]
      for name in names:
        value = result['metadata']['SUBDATASETS'][name]
        prefix, path, suffix = value.split(':')
        path = os.path.basename(path.strip('"'))
        result['metadata']['SUBDATASETS'][name] = f'{prefix}:"{path}":{suffix}'

    # Try to be more obvious with failures in the unnamed metadata block.
    # TODO(schwehr): Remove the result part of the if.
    if '' in expect['metadata'] and '' in result['metadata']:
      expect_metadata = expect['metadata']['']
      result_metadata = result['metadata']['']

      # Special case for GOES DQF band.
      expect_metadata.pop('DQF__FillValue', None)
      result_metadata.pop('DQF__FillValue', None)

      self.assertEqual(set(expect_metadata), set(result_metadata))
      for key, value in expect_metadata.items():
        self.assertEqual(result_metadata[key], value, key)

    # TODO(schwehr): Remove when all json files have been regenerated with stac
    if 'stac' in expect and 'stac' in result:
      stac_expect = expect.pop('stac')
      stac_result = result.pop('stac')
      self.assertStacAlmostEqual(stac_result, stac_expect)
    elif 'stac' not in expect and 'stac' in result:
      result.pop('stac')

    self.assertEqual(result, expect, self.filepath)


def _GetExtentField(json_info: dict[str, Any]) -> str | None:
  """The extent field must be only one of extent or wgs84Extent."""
  has_extent = 'extent' in json_info
  has_wgs84 = 'wgs84Extent' in json_info

  if has_extent and not has_wgs84:
    return 'extent'
  if not has_extent and has_wgs84:
    return 'wgs84Extent'

  return None


def MaybeWriteOutputFile(filename: str, data: Any) -> None:
  """Write a file from a test if allowed."""

  if 'TEST_UNDECLARED_OUTPUTS_DIR' not in os.environ:
    logging.error('Not allowed to write to sponge from the test.')
    return

  output_dir = os.environ['TEST_UNDECLARED_OUTPUTS_DIR']
  filepath = os.path.join(output_dir, os.path.basename(filename))
  with open(filepath, 'w') as f:
    f.write(data)
