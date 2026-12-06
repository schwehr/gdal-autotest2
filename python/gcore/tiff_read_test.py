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
#
# This is a complete rewrite of a file licensed as follows:
#
# Copyright (c) 2003, Frank Warmerdam <warmerdam@pobox.com>
#
# This library is free software; you can redistribute it and/or
# modify it under the terms of the GNU Library General Public
# License as published by the Free Software Foundation; either
# version 2 of the License, or (at your option) any later version.
#
# This library is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
# Library General Public License for more details.
#
# You should have received a copy of the GNU Library General Public
# License along with this library; if not, write to the
# Free Software Foundation, Inc., 59 Temple Place - Suite 330,
# Boston, MA 02111-1307, USA.

"""Test geotiff reading.

Format is described here:

https://gdal.org/drivers/raster/gtiff.html

Rewrite of tiff_read.py:

https://github.com/OSGeo/gdal/blob/master/autotest/gcore/tiff_read.py
"""

import os
import pathlib
import shutil
import unittest

from osgeo import gdal
from osgeo import osr

from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

DRIVER = gdrivers_util.GTIFF_DRIVER
EXT = '.tif'

# Unit default transform:
# 0 - Top left x: 0
# 1 - E-W resolution: 1
# 2 - No rotation
# 3 - Top left y: 0
# 4 - No rotation
# 5 - N-S resolution: 1
EMPTY_GEOTRANSFORM = (0.0, 1.0, 0.0, 0.0, 0.0, 1.0)


class TestReadGtiff(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)
    gdal.DontUseExceptions()

  def getTestFilePath(self, filename):
    return gcore_util.GetTestFilePath(os.path.join(DRIVER, filename))

  def test_driver(self):
    self.CheckDriver()

  def test_info(self):
    for base in ('byte', 'int10', 'int12', 'int16', 'int24', 'int32', 'int64'):
      filepath = self.getTestFilePath(base + EXT)
      self.CheckOpen(filepath)
      self.CheckInfo()
    for base in ('uint16', 'uint32', 'uint64'):
      filepath = self.getTestFilePath(base + EXT)
      self.CheckOpen(filepath)
      self.CheckInfo()
    for base in ('cint16', 'cint32'):
      filepath = self.getTestFilePath(base + EXT)
      self.CheckOpen(filepath)
      self.CheckInfo()
    for base in ('float16', 'float24', 'float32', 'float64'):
      filepath = self.getTestFilePath(base + EXT)
      self.CheckOpen(filepath)
      self.CheckInfo()
    for base in ('cfloat32', 'cfloat64'):
      filepath = self.getTestFilePath(base + EXT)
      self.CheckOpen(filepath)
      self.CheckInfo()
    for base in ('float32_minwhite', 'minfloat'):
      filepath = self.getTestFilePath(base + EXT)
      self.CheckOpen(filepath)
      self.CheckInfo()
    for base in ('rgba-float32', 'rgba-float64', 'rgba-cfloat64'):
      filepath = self.getTestFilePath(base + '.tif')
      self.CheckOpen(filepath)
      self.CheckInfo()

    # Earth Engine export style.
    filepath = self.getTestFilePath('float32-guuu.tif')
    self.CheckOpen(filepath)
    self.CheckInfo()

  def test_tiff_read_offset(self):
    basename = gcore_util.GetTestFilePath('byte.tif')
    filepaths = [extra + basename for extra in ('', 'GTIFF_DIR:off:408:',
                                                'GTIFF_DIR:1:')]
    for filepath in filepaths:
      self.CheckOpen(filepath)
      self.CheckGeoTransform((440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0))
      self.CheckBand(1, 4672, gdal.GDT_Byte)

  def test_grey_alpha(self):
    filepath = gcore_util.GetTestFilePath('stefan_full_greyalpha.tif')

    self.CheckOpen(filepath)
    self.CheckGeoTransform(EMPTY_GEOTRANSFORM)
    self.CheckBand(1, 1970, gdal.GDT_Byte)
    self.CheckBand(2, 10807, gdal.GDT_Byte)
    self.assertEqual(self.src.RasterCount, 2)  # pyrefly: ignore[missing-attribute]
    self.assertEqual(self.src.GetRasterBand(2).GetRasterColorInterpretation(),  # pyrefly: ignore[missing-attribute]
                     gdal.GCI_AlphaBand)

  def test_rgb_alpha(self):
    filepath = gcore_util.GetTestFilePath('stefan_full_rgba.tif')

    self.CheckOpen(filepath)
    self.CheckGeoTransform(EMPTY_GEOTRANSFORM)
    for i, checksum in enumerate((12603, 58561, 36064, 10807)):
      band_num = i+1
      self.CheckBand(band_num, checksum, gdal.GDT_Byte)

    self.assertEqual(self.src.RasterCount, 4)  # pyrefly: ignore[missing-attribute]
    self.assertEqual(self.src.GetRasterBand(4).GetRasterColorInterpretation(),  # pyrefly: ignore[missing-attribute]
                     gdal.GCI_AlphaBand)

  def test_rgb_undefined(self):
    filename = 'stefan_full_rgba_photometric_rgb.tif'
    filepath = gcore_util.GetTestFilePath(filename)

    self.CheckOpen(filepath)
    self.CheckGeoTransform(EMPTY_GEOTRANSFORM)

    for i, checksum in enumerate((12603, 58561, 36064, 10807)):
      band_num = i+1
      self.CheckBand(band_num, checksum, gdal.GDT_Byte)

    self.assertEqual(self.src.RasterCount, 4)  # pyrefly: ignore[missing-attribute]
    self.assertEqual(self.src.GetRasterBand(4).GetRasterColorInterpretation(),  # pyrefly: ignore[missing-attribute]
                     gdal.GCI_Undefined)

  def test_cmyk_rgba(self):
    filepath = gcore_util.GetTestFilePath('rgbsmall_cmyk.tif')

    self.CheckOpen(filepath)
    self.CheckGeoTransform(EMPTY_GEOTRANSFORM)

    # Make sure all bands are read correctly.
    for i, checksum in enumerate((23303, 25101, 8782, 30658)):
      band_num = i+1
      self.CheckBand(band_num, checksum, gdal.GDT_Byte)
    self.assertEqual(self.src.RasterCount, 4)  # pyrefly: ignore[missing-attribute]

    self.assertEqual(self.src.GetMetadata('IMAGE_STRUCTURE'),  # pyrefly: ignore[missing-attribute]
                     {'INTERLEAVE': 'PIXEL', 'SOURCE_COLOR_SPACE': 'CMYK'})

    rgba_bands = (gdal.GCI_RedBand, gdal.GCI_GreenBand, gdal.GCI_BlueBand,
                  gdal.GCI_AlphaBand)
    for i, band_type in enumerate(rgba_bands):
      band_num = i+1
      band = self.src.GetRasterBand(band_num)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(band.GetRasterColorInterpretation(), band_type)

  def test_cmyk_raw(self):
    filepath = gcore_util.GetTestFilePath('rgbsmall_cmyk.tif')
    self.CheckOpen('GTIFF_RAW:' + filepath)
    self.CheckBand(1, 29430, gdal.GDT_Byte)

    cmyk_bands = (gdal.GCI_CyanBand, gdal.GCI_MagentaBand, gdal.GCI_YellowBand,
                  gdal.GCI_BlackBand)
    for i, band_type in enumerate(cmyk_bands):
      band_num = i+1
      band = self.src.GetRasterBand(band_num)  # pyrefly: ignore[missing-attribute]
      self.assertEqual(band.GetRasterColorInterpretation(), band_type)

  # Do not test Old JPEG - not included in google3.

  def test_gzip(self):
    filepath = gcore_util.GetTestFilePath('byte.tif.gz')

    self.CheckOpen('/vsigzip/' + filepath)
    self.CheckGeoTransform((440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0))
    self.CheckBand(1, 4672, gdal.GDT_Byte)

  def test_zips(self):
    for filename in ('byte.tif.zip/byte.tif', 'byte.tif.zip',
                     'onefileinsubdir.zip/' +
                     'onefileinsubdir/byte.tif', 'onefileinsubdir.zip',
                     'twofileinsubdir.zip/twofileinsubdir/byte.tif'):
      filepath = gcore_util.GetTestFilePath(filename)

      self.CheckOpen('/vsizip/' + filepath)
      self.CheckGeoTransform((440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0))
      self.CheckBand(1, 4672, gdal.GDT_Byte)

  def test_tars(self):
    for filename in ('byte.tar/byte.tif', 'byte.tar',
                     'byte.tgz/byte.tif', 'byte.tgz'):
      filepath = gcore_util.GetTestFilePath(filename)
      self.CheckOpen('/vsitar/' + filepath)
      self.CheckGeoTransform((440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0))
      self.CheckBand(1, 4672, gdal.GDT_Byte)

  def test_grads(self):
    """Non-degree angular units (#601)."""
    filepath = gcore_util.GetTestFilePath('test_gf.tif')
    self.CheckOpen(filepath)
    self.CheckGeoTransform((827000.0, 0.5, 0.0, 2224000.0, 0.0, -0.5))
    self.CheckBand(1, 1218, gdal.GDT_Byte)
    # TODO(schwehr): difference between GetProjection and GetProjectionRef?
    prj = ('PROJCS["NTF (Paris) / Lambert zone II",'
           '   GEOGCS["NTF (Paris)",'
           '       DATUM["Nouvelle_Triangulation_Francaise_Paris",'
           '           SPHEROID["Clarke 1880 (IGN)",6378249.2,293.466021293627,'
           '               AUTHORITY["EPSG","7011"]],'
           '           TOWGS84[-168,-60,320,0,0,0,0],'
           '           AUTHORITY["EPSG","6807"]],'
           '       PRIMEM["Paris",2.33722916999999,'
           '           AUTHORITY["EPSG","8903"]],'
           '       UNIT["grad",0.0157079632679489,'
           '           AUTHORITY["EPSG","9105"]],'
           '       AUTHORITY["EPSG","4807"]],'
           '   PROJECTION["Lambert_Conformal_Conic_1SP"],'
           '   PARAMETER["latitude_of_origin",52],'
           '   PARAMETER["central_meridian",0],'
           '   PARAMETER["scale_factor",0.99987742],'
           '   PARAMETER["false_easting",600000],'
           '   PARAMETER["false_northing",2200000],'
           '   UNIT["metre",1,'
           '       AUTHORITY["EPSG","9001"]],'
           '   AXIS["Easting",EAST],'
           '   AXIS["Northing",NORTH],'
           '   AUTHORITY["EPSG","27572"]]')
    with gdal.quiet_errors():
      # This gives the following warning:
      #   Warning 1: CRS EPSG:27582 is deprecated. Its non-deprecated
      #   replacement EPSG:27572 will be used instead.
      self.CheckProjection(prj)

  # Requires ESRI_BUILD=YES and google3 is not going to build with ArcGIS Pro.
  # def test_erdas_citation_parsing(self):

  def test_linear_parm_units_correct(self):
    filepath = gcore_util.GetTestFilePath('spaf27_correct.tif')
    self.CheckOpen(filepath)
    prj = ('PROJCS["NAD27 / California zone VI",'
           '    GEOGCS["NAD27",'
           '        DATUM["North_American_Datum_1927",'
           '            SPHEROID["Clarke 1866",6378206.4,294.9786982139006,'
           '                AUTHORITY["EPSG","7008"]],'
           '            AUTHORITY["EPSG","6267"]],'
           '        PRIMEM["Greenwich",0],'
           '        UNIT["degree",0.0174532925199433],'
           '        AUTHORITY["EPSG","4267"]],'
           '    PROJECTION["Lambert_Conformal_Conic_2SP"],'
           '    PARAMETER["standard_parallel_1",33.8833333333333],'
           '    PARAMETER["standard_parallel_2",32.7833333333333],'
           '    PARAMETER["latitude_of_origin",32.1666666666667],'
           '    PARAMETER["central_meridian",-116.25],'
           '    PARAMETER["false_easting",2000000],'
           '    PARAMETER["false_northing",0],'
           '    UNIT["US survey foot",0.3048006096012192,'
           '        AUTHORITY["EPSG","9003"]]]')
    self.CheckProjection(prj)
    srs = osr.SpatialReference(self.src.GetProjectionRef())  # pyrefly: ignore[missing-attribute]
    self.assertAlmostEqual(srs.GetProjParm(osr.SRS_PP_FALSE_EASTING), 2000000)

  def test_linear_parm_units_broken(self):
    filepath = gcore_util.GetTestFilePath('spaf27_brokengdal.tif')
    self.CheckOpen(filepath)
    prj = ('PROJCS["NAD27 / California zone VI",'
           '    GEOGCS["NAD27",'
           '        DATUM["North_American_Datum_1927",'
           '            SPHEROID["Clarke 1866",6378206.4,294.9786982138982,'
           '                AUTHORITY["EPSG","7008"]],'
           '            AUTHORITY["EPSG","6267"]],'
           '        PRIMEM["Greenwich",0],'
           '        UNIT["degree",0.0174532925199433],'
           '        AUTHORITY["EPSG","4267"]],'
           '    PROJECTION["Lambert_Conformal_Conic_2SP"],'
           '    PARAMETER["standard_parallel_1",33.8833333333333],'
           '    PARAMETER["standard_parallel_2",32.7833333333333],'
           '    PARAMETER["latitude_of_origin",32.1666666666667],'
           '    PARAMETER["central_meridian",-116.25],'
           '    PARAMETER["false_easting",609601.2192024381],'
           '    PARAMETER["false_northing",0],'
           '    UNIT["US survey foot",0.3048006096012192,'
           '        AUTHORITY["EPSG","9003"]]]')
    self.CheckProjection(prj)
    srs = osr.SpatialReference(self.src.GetProjectionRef())  # pyrefly: ignore[missing-attribute]
    self.assertAlmostEqual(srs.GetProjParm(osr.SRS_PP_FALSE_EASTING),
                           609601.219202438)

  def test_linear_parm_units_epsg(self):
    filepath = gcore_util.GetTestFilePath('spaf27_epsg.tif')
    self.CheckOpen(filepath)
    prj = ('PROJCS["NAD27 / California zone VI",'
           '    GEOGCS["NAD27",'
           '        DATUM["North_American_Datum_1927",'
           '            SPHEROID["Clarke 1866",6378206.4,294.9786982139006,'
           '                AUTHORITY["EPSG","7008"]],'
           '            AUTHORITY["EPSG","6267"]],'
           '        PRIMEM["Greenwich",0],'
           '        UNIT["degree",0.0174532925199433],'
           '        AUTHORITY["EPSG","4267"]],'
           '    PROJECTION["Lambert_Conformal_Conic_2SP"],'
           '    PARAMETER["standard_parallel_1",33.88333333333333],'
           '    PARAMETER["standard_parallel_2",32.78333333333333],'
           '    PARAMETER["latitude_of_origin",32.16666666666666],'
           '    PARAMETER["central_meridian",-116.25],'
           '    PARAMETER["false_easting",2000000],'
           '    PARAMETER["false_northing",0],'
           '    UNIT["US survey foot",0.3048006096012192,'
           '        AUTHORITY["EPSG","9003"]],'
           '    AUTHORITY["EPSG","26746"]]')
    self.CheckProjection(prj)

    srs = osr.SpatialReference(self.src.GetProjectionRef())  # pyrefly: ignore[missing-attribute]
    self.assertAlmostEqual(srs.GetProjParm(osr.SRS_PP_FALSE_EASTING), 2000000)

  def test_linear_parm_units2(self):
    files = ('spaf27_markedcorrect.tif', 'spaf27_markedcorrect.tif',
             'spaf27_brokengdal.tif')
    with gdal.config_option('GTIFF_LINEAR_UNITS', 'BROKEN'):
      for filename in files:
        filepath = gcore_util.GetTestFilePath(filename)
        self.CheckOpen(filepath)
        srs = osr.SpatialReference(self.src.GetProjectionRef())  # pyrefly: ignore[missing-attribute]
        self.assertAlmostEqual(srs.GetProjParm(osr.SRS_PP_FALSE_EASTING),
                               2000000)

  def test_g4_split(self):
    filepath = gcore_util.GetTestFilePath('slim_g4.tif')
    self.CheckOpen(filepath)
    self.CheckBand(1, 3322, gdal.GDT_Byte)
    block_size = self.src.GetRasterBand(1).GetBlockSize()  # pyrefly: ignore[missing-attribute]
    self.assertEqual(block_size, [1000, 1])

  def test_multi_images(self):
    filepath = gcore_util.GetTestFilePath('twoimages.tif')
    self.CheckOpen(filepath)
    self.CheckBand(1, 4672, gdal.GDT_Byte)
    md_expected = {
        'SUBDATASET_1_NAME': 'GTIFF_DIR:1:'+filepath,
        'SUBDATASET_1_DESC': 'Page 1 (20P x 20L x 1B)',
        'SUBDATASET_2_NAME': 'GTIFF_DIR:2:'+filepath,
        'SUBDATASET_2_DESC': 'Page 2 (20P x 20L x 1B)'}
    self.assertEqual(self.src.GetMetadata('SUBDATASETS'), md_expected)  # pyrefly: ignore[missing-attribute]

    for filenum in (1, 2):
      self.CheckOpen(f'GTIFF_DIR:{filenum}:{filepath}')
      self.CheckBand(1, 4672, gdal.GDT_Byte)

  def test_vsi_mem(self):
    filepath = '/vsimem/tiffinmem'
    with open(gcore_util.GetTestFilePath('byte.tif'), 'rb') as f:
      data = f.read()
    gdal.FileFromMemBuffer(filepath, data)
    with gcore_util.GdalUnlinkWhenDone(filepath):
      self.CheckOpen(filepath)
      # TODO(schwehr): Allow CheckOpen to take gdal.GA_Update.
      self.src = gdal.Open(filepath, gdal.GA_Update)
      self.CheckBand(1, 4672, gdal.GDT_Byte)
      self.src.GetRasterBand(1).Fill(0)
      # TODO(schwehr): need self.src = None?

      self.CheckOpen(filepath)
      self.CheckBand(1, 0, gdal.GDT_Byte)

      self.CheckOpen('/vsimem\\tiffinmem')
      self.CheckBand(1, 0, gdal.GDT_Byte)

  def test_vsi_zip_mem(self):
    filepath = '/vsimem/tiffinmem.zip'
    with open(gcore_util.GetTestFilePath('byte.tif.zip'), 'rb') as f:
      data = f.read()
    gdal.FileFromMemBuffer(filepath, data)
    with gcore_util.GdalUnlinkWhenDone(filepath):
      self.CheckOpen('/vsizip/' + filepath + '/byte.tif')
      self.CheckBand(1, 4672, gdal.GDT_Byte)

  def test_tiff_ProjectedCSTypeGeoKey_only(self):
    filepath = gcore_util.GetTestFilePath('ticket3019.tif')
    self.CheckOpen(filepath)
    prj = ('PROJCS["WGS 84 / UTM zone 31N",'
           '  GEOGCS["WGS 84",'
           '    DATUM["WGS_1984",'
           '      SPHEROID["WGS 84",6378137,298.257223563,'
           '        AUTHORITY["EPSG","7030"]],'
           '      AUTHORITY["EPSG","6326"]],'
           '    PRIMEM["Greenwich",0],'
           '    UNIT["degree",0.0174532925199433],'
           '    AUTHORITY["EPSG","4326"]],'
           '  PROJECTION["Transverse_Mercator"],'
           '  PARAMETER["latitude_of_origin",0],'
           '  PARAMETER["central_meridian",3],'
           '  PARAMETER["scale_factor",0.9996],'
           '  PARAMETER["false_easting",500000],'
           '  PARAMETER["false_northing",0],'
           '  UNIT["metre",1,'
           '    AUTHORITY["EPSG","9001"]],'
           '  AUTHORITY["EPSG","32631"]]')
    self.CheckProjection(prj)
    self.assertIn('WGS 84 / UTM zone 31N', self.src.GetProjection())  # pyrefly: ignore[missing-attribute]

  def test_ModelTypeGeoKeyOnly(self):
    filepath = gcore_util.GetTestFilePath('ModelTypeGeoKey_only.tif')
    self.CheckOpen(filepath)
    prj = ('LOCAL_CS["unnamed",'
           '  GEOGCS["unknown",'
           '   DATUM["unknown",'
           '    SPHEROID["unretrievable - using WGS84",6378137,298.257223563]],'
           '   PRIMEM["Greenwich",0],'
           '   UNIT[,0.0174532925199433]],'
           '  UNIT["unknown",1]]')
    self.CheckProjection(prj)

  # TODO(schwehr): Give this another go over.
  @unittest.skipIf('TIFF_JPEG12_ENABLED=YES' not in
                   gdal.VersionInfo('BUILD_INFO'),
                   'Need 12 bit jpeg support')
  def test_tiff_12bitjpeg(self):
    with gdal.config_option('CPL_ACCUM_ERROR_MSG', 'ON'):
      filepath = gcore_util.GetTestFilePath('mandrilmini_12bitjpeg.tif')
      gdal.ErrorReset()  # TODO(schwehr): needed?
      with gdal.quiet_errors():
        with gcore_util.GdalUnlinkWhenDone('mandrilmini_12bitjpeg.tif.aux.xml'):
          self.CheckOpen(filepath)
          self.src.GetRasterBand(1).ReadRaster(0, 0, 1, 1)  # pyrefly: ignore[missing-attribute]
          stats = self.src.GetRasterBand(1).GetStatistics(0, 1)  # pyrefly: ignore[missing-attribute]
          self.assertTrue(stats[2] > 2150 and stats[2] < 2180)

  def test_tiff_read_stats_from_pam(self):
    with gdal.config_option('GDAL_PAM_ENABLED', 'ON'):
      filepath = gcore_util.GetTestFilePath('byte.tif')
      proxy_dir = gdal.GetConfigOption('GDAL_PAM_PROXY_DIR')
      pam_filename = 'unknown'
      if proxy_dir:
        pam_filename = os.path.basename(filepath) + '.aux.xml'
        pam_filepath = os.path.join(gdal.GetConfigOption('GDAL_PAM_PROXY_DIR'),
                                    pam_filename)
      else:
        pam_filepath = filepath + '.aux.xml'
      if os.path.exists(pam_filepath):
        os.remove(pam_filepath)

      self.CheckOpen(filepath)
      # PAM behavior is different between local runs and forge runs.
      metadata = self.src.GetRasterBand(1).GetMetadata()  # pyrefly: ignore[missing-attribute]
      if metadata:
        self.assertEqual(
            self.src.GetRasterBand(1).GetMetadata(), {  # pyrefly: ignore[missing-attribute]
                'STATISTICS_MAXIMUM': '255',
                'STATISTICS_MEAN': '126.765',
                'STATISTICS_MINIMUM': '74',
                'STATISTICS_STDDEV': '22.928470838676',
                'STATISTICS_VALID_PERCENT': '100',
            })
      stats = self.src.GetRasterBand(1).GetStatistics(0, 1)  # pyrefly: ignore[missing-attribute]
      self.assertIterAlmostEqual(stats, [74.0, 255.0, 126.765, 22.92847083])
      self.src = None  # Force flushing of the pam file.
      if proxy_dir:
        dir_files = gdal.ReadDir(gdal.GetConfigOption('GDAL_PAM_PROXY_DIR'))
        matches = [filename for filename in dir_files
                   if filename.endswith(pam_filename)]
        self.assertLen(matches, 1)
      else:
        self.assertTrue(os.path.exists(pam_filepath),
                        'pam file missing: ' + pam_filepath)

      self.CheckOpen(filepath)
      assert self.src
      band = self.src.GetRasterBand(1)
      assert band
      stats = band.GetStatistics(0, 0)
      self.assertIterAlmostEqual(stats, [74.0, 255.0, 126.765, 22.928470838676])

  def test_tiff_read_from_tab(self):
    with gcore_util.TestTemporaryDirectory(prefix='GeoRefFromTab') as tmpdir:
      basepath = os.path.join(tmpdir, 'read_from_tab')
      filepath = basepath + '.tif'
      tabpath = basepath + '.tab'
      test_tif = self.driver.Create(filepath, 1, 1)
      self.assertTrue(test_tif)
      test_tif = None  # pylint: disable=unused-variable

      # TODO(schwehr): gdal autotest wanted mode of 'wt'
      with open(tabpath, 'w') as tabfile:
        tabfile.write('\n'.join(('!table',
                                 '!version 300',
                                 '!charset WindowsLatin1',
                                 '',
                                 'Definition Table',
                                 '  File "HP.TIF"',
                                 '  Type "RASTER"',
                                 '  (400000,1200000) (0,4000) Label "Pt 1",',
                                 '  (500000,1200000) (4000,4000) Label "Pt 2",',
                                 '  (500000,1300000) (4000,0) Label "Pt 3",',
                                 '  (400000,1300000) (0,0) Label "Pt 4"',
                                 '  CoordSys Earth Projection 8, 79, "m", -2, '
                                 + '49, 0.9996012717, 400000, -100000',
                                 '  Units "m"')))
      self.CheckOpen(filepath)
      self.CheckGeoTransform((400000.0, 25.0, 0.0, 1300000.0, 0.0, -25.0))
      prj = ('PROJCS["unnamed",'
             '    GEOGCS["unnamed",'
             '        DATUM["OSGB_1936",'
             '            SPHEROID["Airy 1930",6377563.396,299.3249646],'
             '            TOWGS84[375,-111,431,-0,-0,-0,0]],'
             '        PRIMEM["Greenwich",0],'
             '        UNIT["degree",0.0174532925199433]],'
             '    PROJECTION["Transverse_Mercator"],'
             '    PARAMETER["latitude_of_origin",49],'
             '    PARAMETER["central_meridian",-2],'
             '    PARAMETER["scale_factor",0.9996012717],'
             '    PARAMETER["false_easting",400000],'
             '    PARAMETER["false_northing",-100000],'
             '    UNIT["Meter",1]]')
      self.CheckProjection(prj)
      self.assertIn(
          'Ordnance_Survey_of_Great_Britain_1936',
          self.src.GetProjection(),  # pyrefly: ignore[missing-attribute]
      )

  def test_tiff_read_pixelispoint(self):
    filepath = gcore_util.GetTestFilePath('byte_point.tif')
    with gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'FALSE'):
      self.CheckOpen(filepath)
      self.CheckGeoTransform((440690.0, 60.0, 0.0, 3751350.0, 0.0, -60.0))
    with gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'TRUE'):
      self.CheckOpen(filepath)
      self.CheckGeoTransform((440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0))

  def test_tiff_read_geomatrix(self):
    filepath = gcore_util.GetTestFilePath('geomatrix.tif')
    with gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'FALSE'):
      self.CheckOpen(filepath)
      self.CheckGeoTransform((1841001.75, 1.5, -5.0, 1144003.25, -5.0, -1.5))
    with gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'TRUE'):
      self.CheckOpen(filepath)
      self.CheckGeoTransform((1841000.0, 1.5, -5.0, 1144000.0, -5.0, -1.5))

  # TODO(schwehr): test_tiff_read_tiepoints_pixelispoint

  def test_corrupted(self):
    filepath = gcore_util.GetTestFilePath('corrupted_gtiff_tags.tif')
    with gdal.quiet_errors():
      gdal.Open(filepath)
    err_msg = gdal.GetLastErrorMsg()
    self.assertIn(
        'TIFFFetchNormalTag:IO error during reading of '
        '"GeoASCIIParams"; tag ignored',
        err_msg,
    )
    self.assertIn('IO error during', err_msg)
    # TODO(schwehr): when does 'Error fetching data for field' occur?

  def test_tiff_read_tag_without_null_byte(self):
    filepath = gcore_util.GetTestFilePath('tag_without_null_byte.tif')
    # TODO(schwehr): why no error handler in autotest and not resetting errors?
    with gdal.quiet_errors():
      gdal.Open(filepath)
    self.assertTrue(gdal.GetLastErrorType())
    # TODO(schwehr): where are the error numbers defined?  Are they stable?

  def test_tiff_read_buggy_packbits(self):
    filepath = gcore_util.GetTestFilePath('byte_buggy_packbits.tif')
    with gdal.config_option('GTIFF_IGNORE_READ_ERRORS', None):
      self.CheckOpen(filepath)
    with gdal.quiet_errors():
      self.assertIsNone(self.src.ReadRaster(0, 0, 20, 20))  # pyrefly: ignore[missing-attribute]

    with gdal.config_option('GTIFF_IGNORE_READ_ERRORS', 'YES'):
      self.CheckOpen(filepath)
    with gdal.quiet_errors():
      self.assertIsNotNone(self.src.ReadRaster(0, 0, 20, 20))  # pyrefly: ignore[missing-attribute]

  def test_tiff_read_rpc_txt(self):
    orig_tif = gcore_util.GetTestFilePath('byte.tif')
    orig_txt = gcore_util.GetTestFilePath('test_rpc.txt')
    with gcore_util.TestTemporaryDirectory(prefix='GeoEyeRpcTxt') as tmpdir:
      tmp_tif = os.path.join(tmpdir, 'test.tif')
      tmp_txt = os.path.join(tmpdir, 'test_rpc.txt')
      shutil.copy(orig_tif, tmp_tif)
      shutil.copy(orig_txt, tmp_txt)
      self.CheckOpen(tmp_tif)
      metadata = self.src.GetMetadata('RPC')  # pyrefly: ignore[missing-attribute]
      self.assertEqual(metadata['HEIGHT_OFF'], '+0300.000 meters')
      coefs = [float(val) for val in metadata['LINE_DEN_COEFF'].split()[:2]]
      self.assertAlmostEqual(coefs[0], 1.0)
      self.assertAlmostEqual(coefs[1], -5.207696939454288E-03)

  def test_tiff_read_rpc_tif(self):
    # TIFF with the RPC tag per http://geotiff.maptools.org/rpc_prop.html
    filepath = gcore_util.GetTestFilePath('byte_rpc.tif')
    self.CheckOpen(filepath)
    metadata = self.src.GetMetadata('RPC')  # pyrefly: ignore[missing-attribute]
    self.assertIn('1 -0.00520769693945429', metadata['LINE_DEN_COEFF'])

  def test_tiff_small(self):
    # Create a file in memory from this block of bytes.
    data = (b'\x49\x49\x2A\x00\x08\x00\x00\x00\x04\x00\x00\x01\x03\x00'
            b'\x01\x00\x00\x00\x01\x00\x00\x00\x01\x01\x03\x00\x01\x00'
            b'\x00\x00\x01\x00\x00\x00\x11\x01\x04\x00\x01\x00\x00\x00'
            b'\x00\x00\x00\x00\x17\x01\x04\x00\x01\x00\x00\x00\x01\x00'
            b'\x00\x00')
    gdal.FileFromMemBuffer('/vsimem/small.tif', data)
    filepath = '/vsimem/small.tif'
    with gcore_util.GdalUnlinkWhenDone(filepath):
      self.CheckOpen(filepath)
      self.CheckBand(1, 0, gdal.GDT_Byte)

  def test_tiff_dos_strip_chop(self):
    filepath = gcore_util.GetTestFilePath('dos_strip_chop.tif')
    with gdal.quiet_errors():
      self.CheckOpen(filepath)
      err_msg = gdal.GetLastErrorMsg()
      self.assertIn('StripByteCounts', err_msg)
    # TODO(schwehr): Do self.CheckBand(1, 0, gdal.GDT_Byte).

  def test_tiff_read_exif_and_gps(self):
    filepath = gcore_util.GetTestFilePath('exif_and_gps.tif')
    self.CheckOpen(filepath)
    exif = self.src.GetMetadata('EXIF')  # pyrefly: ignore[missing-attribute]
    expected_exif = {'EXIF_SpectralSensitivity': 'EXIF Spectral Sensitivity',
                     'EXIF_ExifVersion': '0220',
                     'EXIF_GPSVersionID': '0x02 0x02 0x00 0x00',
                     'EXIF_GPSLongitude': '(34) (12) (0)',
                     'EXIF_ComponentsConfiguration': '0x01 0x02 0x03 0x00',
                     'EXIF_GPSLongitudeRef': 'E',
                     'EXIF_GPSLatitudeRef': 'S',
                     'EXIF_GPSLatitude': '(77) (5) (60)'}
    self.assertEqual(exif, expected_exif)

    self.assertEqual(self.src.GetMetadataItem('EXIF_GPSVersionID', 'EXIF'),  # pyrefly: ignore[missing-attribute]
                     '0x02 0x02 0x00 0x00')

  def test_no_exif(self):
    filepath = gcore_util.GetTestFilePath('byte.tif')
    self.CheckOpen(filepath)
    self.assertEqual(self.src.GetMetadata('EXIF'), {})  # pyrefly: ignore[missing-attribute]

  def test_tiff_jpeg_rgba_pixel_interleaved(self):
    filepath = gcore_util.GetTestFilePath('stefan_full_rgba_jpeg_contig.tif')
    self.CheckOpen(filepath)
    self.assertEqual(self.src.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'),  # pyrefly: ignore[missing-attribute]
                     'PIXEL')
    for i, checksum in enumerate([16404, 62700, 37913, 14174]):
      band_num = i+1
      self.CheckBand(band_num, checksum, gdal.GDT_Byte)
      interp = self.src.GetRasterBand(band_num).GetRasterColorInterpretation()  # pyrefly: ignore[missing-attribute]
      self.assertEqual(interp, i + gdal.GCI_RedBand)

  def test_tiff_jpeg_rgba_band_interleaved(self):
    filepath = gcore_util.GetTestFilePath('stefan_full_rgba_jpeg_separate.tif')
    self.CheckOpen(filepath)
    self.assertEqual(self.src.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'),  # pyrefly: ignore[missing-attribute]
                     'BAND')
    for i, checksum in enumerate([16404, 62700, 37913, 14174]):
      band_num = i+1
      self.CheckBand(band_num, checksum, gdal.GDT_Byte)
      interp = self.src.GetRasterBand(band_num).GetRasterColorInterpretation()  # pyrefly: ignore[missing-attribute]
      self.assertEqual(interp, i + gdal.GCI_RedBand)

  def test_YCbCr(self):
    # Was test_tiff_read_online_1, but just moved the file to here as no
    # network access is allowed.
    filepath = gcore_util.GetTestFilePath('imgpb17.tif')
    self.CheckOpen(filepath)
    self.CheckBand(1, 62628, gdal.GDT_Byte)

  # Do not do this as google3 does not allow GDAL to make network connections.
  # test_tiff_read_vsicurl_multirange

  # TODO(schwehr): test_tiff_read_huge4GB
  # TODO(schwehr): test_tiff_read_bigtiff
  # TODO(schwehr): test_tiff_read_tiff_metadata
  # TODO(schwehr): test_tiff_read_irregular_tile_size_jpeg_in_tiff
  # TODO(schwehr): test_tiff_read_irregular_tile_size_jpeg_in_tiff_overview
  # TODO(schwehr): test_tiff_direct_and_virtual_mem_io
  # TODO(schwehr): test_tiff_read_md1
  # TODO(schwehr): test_tiff_read_non_conformant_imd
  # TODO(schwehr): test_tiff_read_md2
  # TODO(schwehr): test_tiff_read_md3
  # TODO(schwehr): test_tiff_read_md4
  # TODO(schwehr): test_tiff_read_md5
  # TODO(schwehr): test_tiff_read_md6
  # TODO(schwehr): test_tiff_read_md7
  # TODO(schwehr): test_tiff_read_md8
  # TODO(schwehr): test_tiff_read_md9
  # TODO(schwehr): test_tiff_read_md10
  # TODO(schwehr): test_tiff_read_md11
  # TODO(schwehr): test_tiff_read_md12
  # TODO(schwehr): test_tiff_read_empty_nodata_tag
  # TODO(schwehr): test_tiff_read_strace_check
  # TODO(schwehr): test_tiff_read_readdir_limit_on_open
  # TODO(schwehr): test_tiff_read_minisblack_as_rgba
  # TODO(schwehr): test_tiff_read_colortable_as_rgba
  # TODO(schwehr): test_tiff_read_logl_as_rgba
  # TODO(schwehr): test_tiff_read_strip_separate_as_rgba
  # TODO(schwehr): test_tiff_read_strip_separate_as_rgba_bis
  # TODO(schwehr): test_tiff_read_tiled_separate_as_rgba
  # TODO(schwehr): test_tiff_read_tiled_separate_as_rgba_bis
  # TODO(schwehr): test_tiff_read_scanline_more_than_2GB
  # TODO(schwehr): test_tiff_read_wrong_number_extrasamples
  # TODO(schwehr): test_tiff_read_one_strip_no_bytecount
  # TODO(schwehr): test_tiff_read_nogeoref
  # TODO(schwehr): test_tiff_read_inconsistent_georef
  # TODO(schwehr): test_tiff_read_gcp_internal_and_auxxml
  # TODO(schwehr): test_tiff_read_aux
  # TODO(schwehr): test_tiff_read_one_band_from_two_bands
  # TODO(schwehr): test_tiff_read_jpeg_cloud_optimized
  # TODO(schwehr): test_tiff_read_corrupted_jpeg_cloud_optimized
  # TODO(schwehr): test_tiff_read_ycbcr_lzw
  # TODO(schwehr): test_tiff_read_ycbcr_int12
  # TODO(schwehr): test_tiff_read_unit_from_srs
  # TODO(schwehr): test_tiff_read_arcgis93_geodataxform_gcp
  # TODO(schwehr): test_tiff_read_arcgis10_geodataxform_gcp_ignored
  # TODO(schwehr): test_tiff_read_block_width_above_32bit
  # TODO(schwehr): test_tiff_read_image_width_above_32bit
  # TODO(schwehr): test_tiff_read_second_image_width_above_32bit
  # TODO(schwehr): test_tiff_read_minimum_tiff_tags_no_warning
  # TODO(schwehr): test_tiff_read_minimum_tiff_tags_with_warning
  # TODO(schwehr): test_tiff_read_unknown_compression
  # TODO(schwehr): test_tiff_read_leak_ZIPSetupDecode
  # TODO(schwehr): test_tiff_read_excessive_memory_TIFFFillStrip
  # TODO(schwehr): test_tiff_read_excessive_memory_TIFFFillStrip2
  # TODO(schwehr): test_tiff_read_excessive_memory_TIFFFillTile
  # TODO(schwehr): test_tiff_read_big_strip
  # TODO(schwehr): test_tiff_read_big_strip_chunky_way
  # TODO(schwehr): test_tiff_read_big_tile
  # TODO(schwehr): test_tiff_read_huge_tile
  # TODO(schwehr): test_tiff_read_huge_number_strips
  # TODO(schwehr): test_tiff_read_huge_implied_number_strips
  # TODO(schwehr): test_tiff_read_many_blocks
  # TODO(schwehr): test_tiff_read_many_blocks_truncated
  # TODO(schwehr): test_tiff_read_uint33
  # TODO(schwehr): test_tiff_read_corrupted_deflate_singlestrip
  # TODO(schwehr): test_tiff_read_packbits_not_enough_data
  # TODO(schwehr): test_tiff_read_toomanyblocks
  # TODO(schwehr): test_tiff_read_toomanyblocks_separate
  # TODO(schwehr): test_tiff_read_size_of_stripbytecount_lower_than_stripcount
  # TODO(schwehr): test_tiff_read_stripoffset_types
  # TODO(schwehr): test_tiff_read_progressive_jpeg_denial_of_service
  # TODO(schwehr): test_tiff_read_old_style_lzw
  # TODO(schwehr): test_tiff_read_mmap_interface
  # TODO(schwehr): test_tiff_read_jpeg_too_big_last_stripe
  # TODO(schwehr): test_tiff_read_negative_scaley

  def test_zstd(self):
    filepath = gcore_util.GetTestFilePath('utmsmall-zstd.tif')
    self.CheckOpen(filepath)
    assert self.src
    self.assertEqual(self.src.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'),
                     'BAND')
    self.assertEqual(
        self.src.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'), 'ZSTD')
    self.assertEqual(
        self.src.GetMetadataItem('PREDICTOR', 'IMAGE_STRUCTURE'), '2')
    self.CheckBand(1, 50054, gdal.GDT_Byte)

  # TODO(schwehr): test_tiff_read_zstd_corrupted
  # TODO(schwehr): test_tiff_read_zstd_corrupted2
  # TODO(schwehr): test_tiff_read_webp
  # TODO(schwehr): test_tiff_read_webp_huge_single_strip
  # TODO(schwehr): test_tiff_read_1bit_2bands
  # TODO(schwehr): test_tiff_read_lerc
  # TODO(schwehr): test_tiff_read_overview_of_external_mask
  # TODO(schwehr): test_tiff_read_ModelTiepointTag_z_non_zero_but_ModelPixelScal
  # TODO(schwehr): test_tiff_read_strip_larger_than_2GB
  # TODO(schwehr): test_tiff_read_deflate_4GB
  # TODO(schwehr): test_tiff_read_cog_strile_arrays_zeroified_when_possible
  # TODO(schwehr): test_tiff_read_cog_vsicurl
  # TODO(schwehr): test_tiff_read_cog_with_mask_vsicurl
  # TODO(schwehr): test_tiff_read_vsicurl_multi_threaded_beyond_advise_read_limi
  # TODO(schwehr): test_tiff_GetMetadataDomainList
  # TODO(schwehr): test_tiff_read_bigtiff_invalid_slong8_for_stripoffsets
  # TODO(schwehr): test_tiff_read_tiff_single_band_with_whitepoint_primarychroma
  # TODO(schwehr): test_tiff_read_geodetic_tiff_grid
  # TODO(schwehr): test_tiff_read_utf8_encoding_issue_2903
  # TODO(schwehr): test_tiff_read_overprecision_nodata_float32
  # TODO(schwehr): test_tiff_read_unhandled_codec_known_name
  # TODO(schwehr): test_tiff_read_unhandled_codec_unknown_name

  # Note that the JXL info tests in gdrivers/gtiff_test.py are more thorough.

  def test_tiff_jxl_read_for_files_created_before_6393(self):
    # Test reading a 4 band jxl tiff created before 3.6 where alpha vs undefined
    # channel handling was not explicitly handled (#6393)
    gdal.ErrorReset()
    filepath = gcore_util.GetTestFilePath('gtiff/jxl-rgbi.tif')
    filepath_orig = gcore_util.GetTestFilePath('gtiff/rgba.tif')
    # with gdal.quiet_errors():
    self.CheckOpen(filepath)
    src_orig = gdal.Open(filepath_orig)

    for i in range(1, self.src.RasterCount + 1):  # pyrefly: ignore[missing-attribute]
      self.assertEqual(
          self.src.GetRasterBand(i).Checksum(),  # pyrefly: ignore[missing-attribute]
          src_orig.GetRasterBand(i).Checksum(),
      )
    # self.assertEqual(gdal.GetLastErrorMsg(), '')

  def test_tiff_read_jxl_deprecated_50002(self):
    """Test reading Compression=50002 deprecated value."""
    filepath = gcore_util.GetTestFilePath('gtiff/byte_jxl_deprecated_50002.tif')
    self.CheckOpen(filepath)
    self.assertEqual(
        self.src.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'), 'JXL'  # pyrefly: ignore[missing-attribute]
    )
    self.assertEqual(self.src.GetRasterBand(1).Checksum(), 4672)  # pyrefly: ignore[missing-attribute]

  def test_tiff_read_jxl_dng_1_7_52546(self):
    """Test reading Compression=52546 value used in DNG 1.7."""
    filepath = gcore_util.GetTestFilePath('gtiff/byte_jxl_dng_1_7_52546.tif')
    self.CheckOpen(filepath)
    self.assertEqual(
        self.src.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'), 'JXL'  # pyrefly: ignore[missing-attribute]
    )
    self.assertEqual(self.src.GetRasterBand(1).Checksum(), 4672)  # pyrefly: ignore[missing-attribute]

  # TODO(schwehr): test_tiff_read_multi_threaded
  # TODO(schwehr): test_tiff_read_multi_threaded_vsicurl
  # TODO(schwehr): test_tiff_read_multi_threaded_vsicurl_window_not_aligned_on_b
  # TODO(schwehr): test_tiff_read_multi_threaded_vsicurl_error_in_IsBlocksAvaila
  # TODO(schwehr): test_tiff_warning_get_metadata_item_PIXELTYPE
  # TODO(schwehr): test_tiff_read_projection_from_esri_xml
  # TODO(schwehr): test_tiff_read_projection_from_esri_xml_get_file_list
  # TODO(schwehr): test_tiff_read_webp_lossless_rgba_alpha_fully_opaque
  # TODO(schwehr): test_tiff_read_jpeg_cached_multi_range_issue_9563
  # TODO(schwehr): test_tiff_read_missing_extrasamples_multi_threaded
  # TODO(schwehr): test_tiff_read_overview_level_open_option_honor_GDAL_DISABLE_
  # TODO(schwehr): test_tiff_read_unrecognized_color_interpretation
  # TODO(schwehr): test_tiff_read_ovr_dimap_pleiades
  # TODO(schwehr): test_tiff_read_vat_dbf
  # TODO(schwehr): test_tiff_read_no_vat_dbf
  # TODO(schwehr): test_tiff_read_corrupted_vat_dbf
  # TODO(schwehr): test_tiff_read_corrupted_lzw

  def test_tiff_read_multithreaded_read_fresh_file(self):
    filename = pathlib.Path('/vsimem/read_multithreaded_read_fresh_file.tif')
    options = ['COMPRESS=DEFLATE', 'NUM_THREADS=2']
    with self.driver.Create(
        filename,
        xsize=100,
        ysize=100,
        bands=1,
        eType=gdal.GDT_Byte,
        options=options,
    ) as ds_out:
      self.assertEqual(ds_out.ReadRaster(0, 0, 100, 100), b'\x00' * (100 * 100))

  def test_tiff_read_multithreaded_read_missing_tilebytecounts_and_offsets(
      self,
  ):
    filename = pathlib.Path(
        self.getTestFilePath('missing_tilebytecounts_and_offsets.tif')
    )

    gdal.UseExceptions()

    with gdal.OpenEx(filename, open_options=['NUM_THREADS=2']) as ds:
      message = 'Error while getting location of block 0'
      with self.assertRaisesRegex(RuntimeError, message):
        ds.ReadRaster()
    gdal.DontUseExceptions()


if __name__ == '__main__':
  googletest.main()
