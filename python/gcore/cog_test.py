# Copyright 2024 Google Inc. All Rights Reserved.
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
# Copyright (c) 2019, Even Rouault <even.rouault at spatialys.com>
#
# SPDX-License-Identifier: MIT

"""Test the Cloud Optimized GeoTIFF (COG) driver.

Format is described here:

https://gdal.org/en/latest/drivers/raster/cog.html

Rewrite of the following file:

https://github.com/OSGeo/gdal/blob/master/autotest/gcore/cog.py
"""
import struct

from osgeo import gdal
from osgeo import osr

from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util
from google3.third_party.gdal.swig.python.samples import validate_cloud_optimized_geotiff

DRIVER = gdrivers_util.COG_DRIVER
EXT = '.tif'


class TestCog(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    gdal.UseExceptions()
    super().setUp(DRIVER, EXT)

  def testDriver(self):
    self.CheckDriver()

  def check_cog(self, filename: str):
    warnings, errors, unused_details = (
        validate_cloud_optimized_geotiff.validate(filename, full_check=True)
    )

    self.assertEmpty(errors)
    self.assertEmpty(warnings)

  def test_cog_basic(self):
    # Use a list so that the entry can be modified in the callback.
    result = [0.0]

    def my_cbk(pct, arg2, arg3):
      del arg2  # Unused.
      del arg3  # Unused.
      assert pct >= result[0]
      result[0] = pct
      return 1

    src_filepath = gcore_util.GetTestFilePath('byte.tif')
    src = gdal.Open(src_filepath)
    self.assertIsNone(src.GetMetadataItem('GDAL_STRUCTURAL_METADATA', 'TIFF'))

    dst_filepath = '/vsimem/cog_basic.tif'

    dst = self.driver.CreateCopy(
        dst_filepath, src, callback=my_cbk, callback_data=result
    )
    src = None  # pylint: disable=unused-variable

    self.assertEqual(result[0], 1.0)
    self.assertIsNotNone(dst)
    dst = None  # pylint: disable=unused-variable

    dst = gdal.Open(dst_filepath)
    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)
    self.assertEqual(dst.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'), 'COG')
    self.assertEqual(
        dst.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'), 'LZW'
    )
    self.assertEqual(dst.GetRasterBand(1).GetOverviewCount(), 0)
    self.assertEqual(dst.GetRasterBand(1).GetBlockSize(), [512, 512])

    expect = '\n'.join([
        'GDAL_STRUCTURAL_METADATA_SIZE=000140 bytes',
        'LAYOUT=IFDS_BEFORE_DATA',
        'BLOCK_ORDER=ROW_MAJOR',
        'BLOCK_LEADER=SIZE_AS_UINT4',
        'BLOCK_TRAILER=LAST_4_BYTES_REPEATED',
        'KNOWN_INCOMPATIBLE_EDITION=NO',
    ]) + '\n '  # Space is needed.

    self.assertEqual(
        dst.GetMetadataItem('GDAL_STRUCTURAL_METADATA', 'TIFF'), expect
    )

    self.check_cog(dst_filepath)

    dst = None  # pylint: disable=unused-variable

    self.driver.Delete(dst_filepath)

  def test_cog_creation_options(self):
    filename = '/vsimem/test_cog_creation_options.tif'
    src_filename = gcore_util.GetTestFilePath('rgbsmall.tif')
    src_ds = gdal.Open(src_filename)

    options = ['COMPRESS=DEFLATE', 'LEVEL=1', 'NUM_THREADS=2']
    with self.driver.CreateCopy(filename, src_ds, options=options) as ds:
      self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 21212)
      self.assertEqual(
          ds.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'), 'DEFLATE'
      )
      self.assertIsNone(ds.GetMetadataItem('PREDICTOR', 'IMAGE_STRUCTURE'))

    self.check_cog(filename)

    filesize = gdal.VSIStatL(filename).size
    self.driver.CreateCopy(
        filename, src_ds, options=['COMPRESS=DEFLATE', 'BIGTIFF=YES', 'LEVEL=1']
    )
    self.assertNotEqual(gdal.VSIStatL(filename).size, filesize)

    self.driver.CreateCopy(
        filename,
        src_ds,
        options=['COMPRESS=DEFLATE', 'PREDICTOR=YES', 'LEVEL=1'],
    )
    self.assertNotEqual(gdal.VSIStatL(filename).size, filesize)
    with gdal.Open(filename) as ds:
      self.assertEqual(ds.GetMetadataItem('PREDICTOR', 'IMAGE_STRUCTURE'), '2')

    self.driver.CreateCopy(
        filename, src_ds, options=['COMPRESS=DEFLATE', 'LEVEL=9']
    )
    # TODO(schwehr): Why is level 9 not smaller in google3?
    self.assertLessEqual(gdal.VSIStatL(filename).size, filesize)

    gdal.Unlink(filename)

  def test_cog_create_other_compression_algorithms(self):
    filename = '/vsimem/test_cog_create_other_compression_algorithms.tif'
    src_filename = gcore_util.GetTestFilePath('rgbsmall.tif')
    src_ds = gdal.Open(src_filename)

    colist = self.driver.GetMetadataItem('DMD_CREATIONOPTIONLIST')

    compression_algorithms = [
        'ZSTD',
        'LZMA',
        'WEBP',
        'LERC',
        'LERC_DEFLATE',
        'LERC_ZSTD',
    ]

    for compression in compression_algorithms:
      with self.driver.CreateCopy(
          filename, src_ds, options=[f'COMPRESS={compression}']
      ) as ds:
        self.assertIn(f'<Value>{compression}', colist)

        result = ds.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE')
        self.assertEqual(result, compression)

        self.check_cog(filename)

    gdal.Unlink(filename)

  def test_cog_creation_of_overviews(self):
    tab = [0]

    def my_cbk(pct, _, arg):
      del arg  # Unused.
      assert pct >= tab[0]
      tab[0] = pct
      return 1

    directory = '/vsimem/test_cog_creation_of_overviews'
    filename = directory + '/cog.tif'
    src_filename = gcore_util.GetTestFilePath('byte.tif')

    src_ds = gdal.Translate(
        '', src_filename, options='-of MEM -outsize 2048 300'
    )

    check_filename = '/vsimem/test_cog_creation_of_overviews_tmp.tif'
    with gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER).CreateCopy(
        check_filename, src_ds, options=['TILED=YES']
    ) as ds:
      ds.BuildOverviews('CUBIC', [2, 4])
      cs1 = ds.GetRasterBand(1).GetOverview(0).Checksum()
      cs2 = ds.GetRasterBand(1).GetOverview(1).Checksum()
    gdal.Unlink(check_filename)

    with self.driver.CreateCopy(
        filename, src_ds, callback=my_cbk, callback_data=tab
    ) as ds:
      self.assertEqual(tab[0], 1.0)
      self.assertIsNotNone(ds)
      # check that the temp file has gone away
      self.assertLen(gdal.ReadDir(directory), 1)

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
      self.assertEqual(band.GetOverviewCount(), 2)
      self.assertEqual(band.GetOverview(0).Checksum(), cs1)
      self.assertEqual(band.GetOverview(1).Checksum(), cs2)

    self.check_cog(filename)

    src_ds = None  # pylint: disable=unused-variable
    gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER).Delete(filename)
    gdal.Unlink(directory)

  def test_cog_single_band_plus_alpha_jpeg_compression(self):
    filename = '/vsimem/cog_single_band_plus_alpha_jpeg_compression.tif'
    src_ds = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER).Create('', 1, 1, 2)
    src_ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_AlphaBand)

    ds = self.driver.CreateCopy(filename, src_ds, options=['COMPRESS=JPEG'])

    self.assertEqual(ds.RasterCount, 1)
    self.assertEqual(ds.GetRasterBand(1).GetMaskFlags(), gdal.GMF_PER_DATASET)

  def test_cog_creation_of_overviews_with_compression(self):
    filename = '/vsimem/cog_creation_of_overviews_with_compression.tif'

    src_filename = gcore_util.GetTestFilePath('byte.tif')
    options = '-of MEM -outsize 2048 300'
    src_ds = gdal.Translate('', src_filename, options=options)

    options = ['COMPRESS=LZW', 'OVERVIEW_COMPRESS=JPEG', 'OVERVIEW_QUALITY=50']
    ds = self.driver.CreateCopy(filename, src_ds, options=options)

    self.assertEqual(ds.GetRasterBand(1).GetOverviewCount(), 2)
    self.assertEqual(ds.GetMetadata('IMAGE_STRUCTURE')['COMPRESSION'], 'LZW')

    with gdal.Open('GTIFF_DIR:2:' + filename) as ds_overview:
      self.assertEqual(
          ds_overview.GetMetadata('IMAGE_STRUCTURE')['COMPRESSION'], 'JPEG'
      )
      self.assertEqual(
          ds_overview.GetMetadata('IMAGE_STRUCTURE')['JPEG_QUALITY'], '50'
      )

    with gdal.Open('GTIFF_DIR:3:' + filename) as ds_overview:
      self.assertEqual(
          ds_overview.GetMetadata('IMAGE_STRUCTURE')['COMPRESSION'], 'JPEG'
      )
      self.assertEqual(
          ds_overview.GetMetadata('IMAGE_STRUCTURE')['JPEG_QUALITY'], '50'
      )

    ds = None  # pylint: disable=unused-variable
    src_ds = None  # pylint: disable=unused-variable

    self.driver.Delete(filename)

  def test_cog_creation_of_overviews_with_mask(self):
    tab = [0]

    def my_cbk(pct, _, arg):
      del arg  # Unused.
      assert pct >= tab[0]
      tab[0] = pct
      return 1

    directory = '/vsimem/test_cog_creation_of_overviews_with_mask'
    src_filename = gcore_util.GetTestFilePath('byte.tif')

    gdal.Mkdir(directory, 0o755)

    src_ds = gdal.Translate(
        '', src_filename, options='-of MEM -outsize 2048 300'
    )
    src_ds.CreateMaskBand(gdal.GMF_PER_DATASET)
    src_ds.GetRasterBand(1).GetMaskBand().WriteRaster(
        0, 0, 1024, 300, b'\xFF', buf_xsize=1, buf_ysize=1
    )

    gtiff_driver = gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER)
    check_filename = '/vsimem/test_cog_creation_of_overviews_with_mask_tmp.tif'
    ds = gtiff_driver.CreateCopy(check_filename, src_ds, options=['TILED=YES'])
    ds.BuildOverviews('CUBIC', [2, 4])
    cs1 = ds.GetRasterBand(1).GetOverview(0).Checksum()
    cs2 = ds.GetRasterBand(1).GetOverview(1).Checksum()
    ds = None  # pylint: disable=unused-variable
    gdal.Unlink(check_filename)

    filename = directory + '/cog.tif'
    with self.driver.CreateCopy(
        filename, src_ds, callback=my_cbk, callback_data=tab
    ) as ds:
      self.assertAlmostEqual(tab[0], 1.0)
      self.assertIsNotNone(ds)
      # check that the temp file has gone away
      self.assertLen(gdal.ReadDir(directory), 1)

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
      self.assertEqual(band.GetOverviewCount(), 2)
      self.assertEqual(band.GetOverview(0).GetBlockSize(), [512, 512])
      self.assertEqual(band.GetOverview(0).Checksum(), cs1)
      self.assertEqual(band.GetOverview(1).Checksum(), cs2)

    self.check_cog(filename)

    gtiff_driver.Delete(filename)
    gdal.Unlink(directory)

  def test_cog_lerc_max_z_error_overview(self):
    filename = '/vsimem/cog_lerc_max_z_error_overview.tif'
    src_filename = gcore_util.GetTestFilePath('gtiff/utm.tif')

    options = '-of COG -co COMPRESS=LERC -outsize 256 256 -co BLOCKSIZE=128'
    with gdal.Translate(
        filename,
        src_filename,
        options=options,
    ) as ds:
      max_z_error = float(ds.GetMetadataItem('MAX_Z_ERROR', '_DEBUG_'))
      self.assertAlmostEqual(max_z_error, 0.0)
      max_z_error_ovr = float(
          ds.GetMetadataItem('MAX_Z_ERROR_OVERVIEW', '_DEBUG_')
      )
      self.assertAlmostEqual(max_z_error_ovr, 0.0)
      ref_cs_main = ds.GetRasterBand(1).Checksum()
      ref_cs_ovr = ds.GetRasterBand(1).GetOverview(0).Checksum()

    options = (
        '-of COG -co COMPRESS=LERC -co MAX_Z_ERROR_OVERVIEW=1.5 '
        '-outsize 256 256 -co BLOCKSIZE=128'
    )
    with gdal.Translate(
        filename,
        src_filename,
        options=options,
    ) as ds:
      max_z_error = float(ds.GetMetadataItem('MAX_Z_ERROR', '_DEBUG_'))
      self.assertAlmostEqual(max_z_error, 0.0)
      max_z_error_ovr = float(
          ds.GetMetadataItem('MAX_Z_ERROR_OVERVIEW', '_DEBUG_')
      )
      self.assertAlmostEqual(max_z_error_ovr, 1.5)

      got_cs_main = ds.GetRasterBand(1).Checksum()
      got_cs_ovr = ds.GetRasterBand(1).GetOverview(0).Checksum()

    self.assertEqual(got_cs_main, ref_cs_main)
    self.assertNotEqual(got_cs_ovr, ref_cs_ovr)

  def test_cog_small_world_to_web_mercator(self):
    tab = [0]

    def my_cbk(pct, _, arg):
      del arg  # Unused.
      assert pct >= tab[0]
      tab[0] = pct
      return 1

    directory = '/vsimem/test_cog_small_world_to_web_mercator'
    gdal.Mkdir(directory, 0o755)
    filename = directory + '/cog.tif'
    src_filename = gcore_util.GetTestFilePath('small_world.tif')
    with gdal.Open(src_filename) as src_ds:
      with self.driver.CreateCopy(
          filename,
          src_ds,
          options=['TILING_SCHEME=GoogleMapsCompatible', 'COMPRESS=JPEG'],
          callback=my_cbk,
          callback_data=tab,
      ) as ds:
        self.assertEqual(tab[0], 1.0)
        self.assertIsNotNone(ds)
        self.assertLen(
            gdal.ReadDir(directory), 1
        )  # check that the temp file has gone away

    with gdal.Open(filename) as ds:
      self.assertEqual(ds.RasterCount, 3)
      self.assertEqual(ds.RasterXSize, 256)
      self.assertEqual(ds.RasterYSize, 256)
      self.assertEqual(ds.GetRasterBand(1).GetMaskFlags(), gdal.GMF_PER_DATASET)
      self.assertEqual(ds.GetRasterBand(1).GetBlockSize(), [256, 256])
      gt = ds.GetGeoTransform()
      self.assertEqual(gt[1], -gt[5])  # yes, checking for strict equality
      expected_gt = [
          -20037508.342789248,
          156543.033928041,
          0.0,
          20037508.342789248,
          0.0,
          -156543.033928041,
      ]
      for i in range(6):
        delta = 1e-10 * abs(expected_gt[i])
        self.assertAlmostEqual(gt[i], expected_gt[i], delta=delta)
      got_cs = [ds.GetRasterBand(i + 1).Checksum() for i in range(3)]
      assert got_cs in (
          [26293, 23439, 14955],
          [26228, 22085, 12992],
          [25088, 23140, 13265],  # libjpeg 9e
      )
      self.assertEqual(ds.GetRasterBand(1).GetMaskBand().Checksum(), 17849)
      self.assertEqual(ds.GetRasterBand(1).GetOverviewCount(), 0)

    self.check_cog(filename)

    gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER).Delete(filename)
    gdal.Unlink(directory)

  def test_cog_byte_to_web_mercator(self):
    tab = [0]

    def my_cbk(pct, _, arg):
      del arg  # Unused.
      assert pct >= tab[0]
      tab[0] = pct
      return 1

    directory = '/vsimem/test_cog_byte_to_web_mercator'
    gdal.Mkdir(directory, 0o755)
    filename = directory + '/cog.tif'
    src_filename = gcore_util.GetTestFilePath('byte.tif')

    with gdal.Open(src_filename) as src_ds:
      with self.driver.CreateCopy(
          filename,
          src_ds,
          options=['TILING_SCHEME=GoogleMapsCompatible', 'ALIGNED_LEVELS=3'],
          callback=my_cbk,
          callback_data=tab,
      ) as ds:
        self.assertEqual(tab[0], 1.0)
        self.assertIsNotNone(ds)
        self.assertLen(
            gdal.ReadDir(directory), 1
        )  # check that the temp file has gone away

    with gdal.Open(filename) as ds:
      self.assertEqual(ds.RasterCount, 2)
      self.assertEqual(ds.RasterXSize, 1024)
      self.assertEqual(ds.RasterYSize, 1024)
      self.assertEqual(
          ds.GetRasterBand(1).GetMaskFlags(),
          gdal.GMF_ALPHA + gdal.GMF_PER_DATASET,
      )
      self.assertEqual(ds.GetRasterBand(1).GetBlockSize(), [256, 256])
      gt = ds.GetGeoTransform()
      self.assertEqual(gt[1], -gt[5])  # yes, checking for strict equality
      expected_gt = [
          -13149614.849955443,
          76.43702828517598,
          0.0,
          4070118.8821290657,
          0.0,
          -76.43702828517598,
      ]
      for i in range(6):
        delta = 1e-10 * abs(expected_gt[i])
        self.assertAlmostEqual(gt[i], expected_gt[i], delta=delta)
      self.assertIn(
          ds.GetRasterBand(1).Checksum(),
          [
              4363,
              4264,  # got on Mac at some point
              4362,  # libjpeg 9d
              4569,  # libjpeg 9e
          ],
      )
      self.assertEqual(ds.GetRasterBand(1).GetMaskBand().Checksum(), 4356)
      self.assertEqual(ds.GetRasterBand(1).GetOverviewCount(), 2)

    self.check_cog(filename)

    # Use our generated COG as the input of the same COG generation:
    # reprojection should be skipped.

    class MyErrorHandler:
      def __init__(self):
        self.debug_msg_list = []
        self.other_msg_list = []

      def handler(self, error_class, err_no, msg):
        del err_no  # Unused.
        if error_class == gdal.CE_Debug:
          self.debug_msg_list.append(msg)
        else:
          self.other_msg_list.append(msg)

    filename2 = directory + '/cog2.tif'
    handler = MyErrorHandler()

    with gdal.Open(filename) as src_ds:
      try:
        gdal.PushErrorHandler(handler.handler)
        gdal.SetCurrentErrorHandlerCatchDebug(True)
        options = ['TILING_SCHEME=GoogleMapsCompatible', 'ALIGNED_LEVELS=3']
        with gdal.config_option('CPL_DEBUG', 'COG'):
          self.driver.CreateCopy(filename2, src_ds, options=options)
      finally:
        gdal.PopErrorHandler()

    gtiff_driver = gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER)
    gtiff_driver.Delete(filename)
    gtiff_driver.Delete(filename2)
    gdal.Unlink(directory)

  def test_cog_byte_to_web_mercator_manual(self):
    directory = '/vsimem/test_cog_byte_to_web_mercator_manual'
    gdal.Mkdir(directory, 0o755)
    filename = directory + '/cog.tif'
    src_filename = gcore_util.GetTestFilePath('byte.tif')

    with gdal.Open(src_filename) as src_ds:
      res = 76.43702828517598
      minx = -13149614.849955443
      maxx = minx + 1024 * res
      maxy = 4070118.8821290657
      miny = maxy - 1024 * res
      with self.driver.CreateCopy(
          filename,
          src_ds,
          options=[
              'BLOCKSIZE=256',
              'TARGET_SRS=EPSG:3857',
              'RES=%.17g' % res,
              f'EXTENT={minx:.17g},{miny:.17g},{maxx:.17g},{maxy:.17g}',
          ],
      ) as ds:
        self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      self.assertEqual(ds.RasterCount, 2)
      self.assertEqual(ds.RasterXSize, 1024)
      self.assertEqual(ds.RasterYSize, 1024)
      band = ds.GetRasterBand(1)
      self.assertEqual(
          band.GetMaskFlags(),
          gdal.GMF_ALPHA + gdal.GMF_PER_DATASET,
      )
      self.assertEqual(band.GetBlockSize(), [256, 256])
      expected_gt = (
          -13149614.849955443,
          76.43702828517598,
          0.0,
          4070118.8821290657,
          0.0,
          -76.43702828517598,
      )
      for a, b, in zip(ds.GetGeoTransform(), expected_gt):
        self.assertAlmostEqual(a, b, delta=1e-10)
      self.assertIn(band.Checksum(), [4363])  # Drop others from upstream.
      self.assertEqual(band.GetMaskBand().Checksum(), 4356)
      self.assertEqual(band.GetOverviewCount(), 2)

    # Check that we correctly round to the closest tile if input bounds are
    # very close to its boundary (less than half a pixel)
    filename2 = directory + '/cog2.tif'
    eps = 0.49 * res
    gdal.Translate(
        filename2,
        filename,
        options=(
            '-of COG -co TILING_SCHEME=GoogleMapsCompatible -a_ullr %.17g %.17g'
            ' %.17g %.17g'
        )
        % (minx - eps, maxy + eps, maxx + eps, miny - eps),
    )
    with gdal.Open(filename2) as ds:
      self.assertEqual(ds.RasterXSize, 1024)
      self.assertEqual(ds.RasterYSize, 1024)
      for a, b in zip(ds.GetGeoTransform(), expected_gt):
        self.assertAlmostEqual(a, b, delta=1e-8)

    gtiff_driver = gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER)
    gtiff_driver.Delete(filename)
    gtiff_driver.Delete(filename2)
    gdal.Unlink(directory)

  def test_cog_overviews_co(self):
    def my_cbk(pct, _, arg):
      del arg  # Unused.
      assert pct >= tab[0]
      tab[0] = pct
      return 1

    directory = '/vsimem/test_cog_overviews_co'
    filename = directory + '/cog.tif'
    src_filename = gcore_util.GetTestFilePath('byte.tif')

    options = '-of MEM -outsize 2048 300'
    src_ds = gdal.Translate('', src_filename, options=options)

    for val in ['NONE', 'FORCE_USE_EXISTING']:
      tab = [0]
      with self.driver.CreateCopy(
          filename,
          src_ds,
          options=['OVERVIEWS=' + val],
          callback=my_cbk,
          callback_data=tab,
      ) as ds:
        self.assertEqual(tab[0], 1.0)
        self.assertIsNotNone(ds)

      with gdal.Open(filename) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
        self.assertEqual(band.GetOverviewCount(), 0)

      # TODO(schwehr): Why is this failing in google3 with this?
      #   The file is greater than 512xH or Wx512, it is recommended to include
      #   internal overviews
      # The file is 2048x300, so it should trigger that assertion.
      # self.check_cog(filename)

    for val in ['AUTO', 'IGNORE_EXISTING']:
      tab = [0]
      with self.driver.CreateCopy(
          filename,
          src_ds,
          options=['OVERVIEWS=' + val],
          callback=my_cbk,
          callback_data=tab,
      ) as ds:
        self.assertEqual(tab[0], 1.0)
        self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
      self.assertEqual(band.GetOverviewCount(), 2)
      self.assertNotEqual(band.GetOverview(0).Checksum(), 0)

    self.check_cog(filename)

    src_ds.BuildOverviews('NONE', [2])

    tab = [0]
    with self.driver.CreateCopy(
        filename,
        src_ds,
        options=['OVERVIEWS=NONE'],
        callback=my_cbk,
        callback_data=tab,
    ) as ds:
      self.assertEqual(tab[0], 1.0)
      self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
      self.assertEqual(band.GetOverviewCount(), 0)
    # TODO(schwehr): Why is this failing in google3 with this?
    #   The file is greater than 512xH or Wx512, it is recommended to include
    #   internal overviews
    # The file is 2048x300, so it should trigger that assertion.
    # self.check_cog(filename)

    tab = [0]
    with self.driver.CreateCopy(
        filename,
        src_ds,
        options=['OVERVIEWS=FORCE_USE_EXISTING'],
        callback=my_cbk,
        callback_data=tab,
    ) as ds:
      self.assertEqual(tab[0], 1.0)
      self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
      self.assertEqual(band.GetOverviewCount(), 1)
      self.assertEqual(band.GetOverview(0).Checksum(), 0)

    self.check_cog(filename)

    tab = [0]
    with self.driver.CreateCopy(
        filename,
        src_ds,
        options=['OVERVIEWS=IGNORE_EXISTING'],
        callback=my_cbk,
        callback_data=tab,
    ) as ds:
      self.assertEqual(tab[0], 1.0)
      self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.Checksum(), src_ds.GetRasterBand(1).Checksum())
      self.assertEqual(band.GetOverviewCount(), 2)
      self.assertNotEqual(band.GetOverview(0).Checksum(), 0)

    self.check_cog(filename)

    gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER).Delete(filename)
    gdal.Unlink(directory)

  def test_cog_invalidation_by_data_change(self):
    filename = '/vsimem/test_cog_invalidation_by_data_change.tif'
    mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    with mem_driver.Create('', 100, 100) as src_ds:
      options = ['COMPRESS=DEFLATE']
      gdal.GetDriverByName('COG').CreateCopy(filename, src_ds, options=options)

    message = 'IGNORE_COG_LAYOUT_BREAK open option set to YES'
    with self.assertRaisesRegex(RuntimeError, message):
      gdal.Open(filename, gdal.GA_Update)

    src_filename = gcore_util.GetTestFilePath('byte.tif')
    with gdal.Open(src_filename) as src_ds:
      data = src_ds.ReadRaster()

    open_options = ['IGNORE_COG_LAYOUT_BREAK=YES']
    with gdal.OpenEx(filename, gdal.GA_Update, open_options=open_options) as ds:
      self.assertEqual(ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'), 'COG')
      ds.GetRasterBand(1).WriteRaster(0, 0, 20, 20, data)
      with gdal.quiet_errors():
        self.assertEqual(ds.FlushCache(), gdal.CE_None)

    with gdal.quiet_errors():
      with gdal.Open(filename) as ds:
        self.assertIsNone(ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'))

    message = 'KNOWN_INCOMPATIBLE_EDITION=YES is declared in the file'
    with self.assertRaisesRegex(AssertionError, message):
      self.check_cog(filename)

    with gdal.quiet_errors():
      gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER).Delete(filename)

  def test_cog_invalidation_by_metadata_change(self):
    filename = '/vsimem/test_cog_invalidation_by_metadata_change.tif'
    with gdal.GetDriverByName(gdrivers_util.MEM_DRIVER).Create(
        '', 1, 1
    ) as src_ds:
      gdal.GetDriverByName('COG').CreateCopy(
          filename, src_ds, options=['COMPRESS=DEFLATE']
      )

    open_options = ['IGNORE_COG_LAYOUT_BREAK=YES']
    with gdal.quiet_errors():
      with gdal.OpenEx(
          filename, gdal.GA_Update, open_options=open_options
      ) as ds:
        ds.GetRasterBand(1).ComputeStatistics(False)

    with gdal.quiet_errors():
      with gdal.Open(filename) as ds:
        self.assertIsNone(ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'))

    with gdal.quiet_errors():
      gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER).Delete(filename)

  # Skip test_cog_northing_easting_and_non_power_of_two_ratios.
  #   Needs the NZTM2000 data that google3 otherwise does not need.

  def test_cog_sparse(self):
    filename = '/vsimem/test_cog_sparse.tif'
    mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    src_ds = mem_driver.Create('', 512, 512)
    src_ds.GetRasterBand(1).Fill(255)
    src_ds.WriteRaster(0, 0, 256, 256, '\x00' * 256 * 256)
    src_ds.WriteRaster(256, 256, 128, 128, '\x00' * 128 * 128)
    src_ds.BuildOverviews('NEAREST', [2])
    self.driver.CreateCopy(
        filename,
        src_ds,
        options=['BLOCKSIZE=128', 'SPARSE_OK=YES', 'COMPRESS=LZW'],
    )
    src_ds_band = src_ds.GetRasterBand(1)

    self.check_cog(filename)

    with gdal.config_option('GTIFF_HAS_OPTIMIZED_READ_MULTI_RANGE', 'YES'):
      with gdal.Open(filename) as ds:
        band = ds.GetRasterBand(1)
        self.assertIsNone(band.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        self.assertIsNone(band.GetMetadataItem('BLOCK_OFFSET_1_0', 'TIFF'))
        self.assertIsNotNone(band.GetMetadataItem('BLOCK_OFFSET_2_0', 'TIFF'))

        overview = band.GetOverview(0)
        self.assertIsNone(overview.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        self.assertIsNotNone(
            overview.GetMetadataItem('BLOCK_OFFSET_1_0', 'TIFF')
        )
        self.assertEqual(
            band.ReadRaster(0, 0, 512, 512),
            src_ds_band.ReadRaster(0, 0, 512, 512),
        )
        self.assertEqual(
            overview.ReadRaster(0, 0, 256, 256),
            src_ds_band.GetOverview(0).ReadRaster(0, 0, 256, 256),
        )

      # TODO(schwehr): cog_sparse_strile_arrays_zeroified_when_possible.tif.

    gdal.Unlink(filename)

  def test_cog_sparse_mask(self):
    filename = '/vsimem/test_cog_sparse_mask.tif'
    mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    src_ds = mem_driver.Create('', 512, 512, 4)
    for i in range(4):
      band = src_ds.GetRasterBand(i + 1)
      band.SetColorInterpretation(gdal.GCI_RedBand + i)
      band.Fill(255)
      band.WriteRaster(0, 0, 256, 256, '\x00' * 256 * 256)
      band.WriteRaster(256, 256, 128, 128, '\x00' * 128 * 128)
    src_ds.BuildOverviews('NEAREST', [2])

    options = [
        'BLOCKSIZE=128',
        'SPARSE_OK=YES',
        'COMPRESS=JPEG',
        'RESAMPLING=NEAREST',
    ]
    self.driver.CreateCopy(filename, src_ds, options=options)
    self.assertEmpty(gdal.GetLastErrorMsg())
    self.check_cog(filename)

    with gdal.config_option('GTIFF_HAS_OPTIMIZED_READ_MULTI_RANGE', 'YES'):
      with gdal.Open(filename) as ds:
        band = ds.GetRasterBand(1)
        self.assertIsNone(band.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        self.assertIsNone(band.GetMetadataItem('BLOCK_OFFSET_1_0', 'TIFF'))
        self.assertIsNotNone(band.GetMetadataItem('BLOCK_OFFSET_2_0', 'TIFF'))

        mask_band = band.GetMaskBand()
        self.assertIsNone(mask_band.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        self.assertIsNone(mask_band.GetMetadataItem('BLOCK_OFFSET_1_0', 'TIFF'))
        self.assertIsNotNone(
            mask_band.GetMetadataItem('BLOCK_OFFSET_2_0', 'TIFF')
        )

        overview = band.GetOverview(0)
        self.assertIsNone(overview.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        self.assertIsNotNone(
            overview.GetMetadataItem('BLOCK_OFFSET_1_0', 'TIFF')
        )
        self.assertIsNone(overview.GetMetadataItem('BLOCK_OFFSET_2_0', 'TIFF'))

        self.assertIsNotNone(
            overview.GetMaskBand().GetMetadataItem('BLOCK_OFFSET_1_0', 'TIFF')
        )

        self.assertEqual(
            band.ReadRaster(0, 0, 512, 512),
            src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512),
        )
        self.assertEqual(
            mask_band.ReadRaster(0, 0, 512, 512),
            src_ds.GetRasterBand(4).ReadRaster(0, 0, 512, 512),
        )

        self.assertEqual(
            overview.ReadRaster(0, 0, 256, 256),
            src_ds.GetRasterBand(1).GetOverview(0).ReadRaster(0, 0, 256, 256),
        )
        self.assertEqual(
            overview.GetMaskBand().ReadRaster(0, 0, 256, 256),
            src_ds.GetRasterBand(4).GetOverview(0).ReadRaster(0, 0, 256, 256),
        )

    gdal.Unlink(filename)

  # TODO: b/328783691 - test_cog_sparse_imagery_0_mask_255
  # TODO: b/328783691 - test_cog_sparse_imagery_0_or_255_mask_255
  # TODO: b/328783691 - test_cog_sparse_imagery_mask_0
  # TODO: b/328783691 - test_cog_zoom_level_strategy
  # TODO: b/328783691 - test_cog_zoom_level
  # TODO: b/328783691 - test_cog_resampling_options
  def test_cog_invalid_warp_resampling(self):
    filename = '/vsimem/test_cog_invalid_warp_resampling.tif'
    src_filename = gcore_util.GetTestFilePath('byte.tif')
    src_ds = gdal.Open(src_filename)

    options = ['TILING_SCHEME=GoogleMapsCompatible', 'RESAMPLING=INVALID']
    with self.assertRaisesRegex(RuntimeError, 'Unknown resampling method'):
      self.driver.CreateCopy(filename, src_ds, options=options)

  # Skip test_cog_overview_size.
  #   Needs the NZTM2000 data that google3 otherwise does not need.

  def test_cog_float32_color_table(self):
    mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    src_ds = mem_driver.Create('', 1024, 1024, 1, gdal.GDT_Float32)
    src_ds.GetRasterBand(1).Fill(1.0)
    ct = gdal.ColorTable()
    src_ds.GetRasterBand(1).SetColorTable(ct)

    gdal.DontUseExceptions()

    filename = '/vsimem/test_cog_float32_color_table.tif'
    with gdal.quiet_errors():
      with self.driver.CreateCopy(filename, src_ds) as ds:
        self.assertIsNotNone(ds)
        band = ds.GetRasterBand(1)
        self.assertIsNone(band.GetColorTable())
        self.assertEqual(struct.unpack('f', ds.ReadRaster(0, 0, 1, 1))[0], 1.0)
        self.assertEqual(
            struct.unpack('f', band.GetOverview(0).ReadRaster(0, 0, 1, 1))[0],
            1.0,
        )

    gdal.UseExceptions()

    gdal.Unlink(filename)

  def test_cog_copy_xmp(self):
    filename = '/vsimem/test_cog_copy_xmp.tif'
    src_filename = gcore_util.GetTestFilePath('byte_with_xmp.tif')

    with gdal.Open(src_filename) as src_ds:
      with self.driver.CreateCopy(filename, src_ds) as ds:
        self.assertIsNotNone(ds)

    with gdal.Open(filename) as ds:
      xmp = ds.GetMetadata('xml:XMP')
      self.assertIn('W5M0MpCehiHzreSzNTczkc9d', xmp[0])

    gdal.Unlink(filename)

  def test_cog_odd_overview_size_and_msk(self):
    filename = '/vsimem/test_cog_odd_overview_size_and_msk.tif'
    mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    src_ds = mem_driver.Create('', 511, 511)
    src_ds.BuildOverviews('NEAR', [2])
    src_ds.CreateMaskBand(gdal.GMF_PER_DATASET)

    options = ['BLOCKSIZE=256']
    with self.driver.CreateCopy(filename, src_ds, options=options) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.GetOverview(0).XSize, 256)
      self.assertEqual(band.GetMaskBand().GetOverview(0).XSize, 256)

    gdal.Unlink(filename)

  # TODO: b/328783691 - test_cog_webp_overview_turn_on_lossy_if_webp_level

  def test_cog_webp_lossless_webp(self):
    filename = '/vsimem/test_cog_webp_lossless_webp.tif'
    src_filename = gcore_util.GetTestFilePath('small_world.tif')
    with gdal.Open(src_filename) as src_ds:
      gdal.ErrorReset()
      options = '-of COG -co COMPRESS=WEBP -co QUALITY=100'
      gdal.Translate(filename, src_ds, options=options)
      self.assertEmpty(gdal.GetLastErrorMsg())
      expect = src_ds.GetRasterBand(1).Checksum()

    with gdal.Open(filename) as ds:
      self.assertEqual(
          ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
          'LOSSLESS',
      )
      self.assertEqual(ds.GetRasterBand(1).Checksum(), expect)

    gdal.Unlink(filename)

  # TODO: b/328783691 - test_cog_overview_count

  def test_cog_overview_count_existing(self):
    filename = '/vsimem/test_cog_overview_count_existing.tif'
    mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    # src_ds = mem_driver.Create("", 512, 512)
    with mem_driver.Create('', 512, 512) as src_ds:
      src_ds.GetRasterBand(1).Fill(255)
      src_ds.BuildOverviews('NONE', [2, 4, 8, 16])
      gdal.Translate(filename, src_ds, options='-of COG -co OVERVIEW_COUNT=3')

    with gdal.Open(filename) as ds:
      band = ds.GetRasterBand(1)
      self.assertEqual(band.GetOverviewCount(), 3)
      self.assertEqual(band.GetOverview(0).Checksum(), 0)

    gdal.Unlink(filename)

  def test_cog_write_jpegxl_alpha(self):
    src_filename = gcore_util.GetTestFilePath('stefan_full_rgba.tif')
    src_ds = gdal.Open(src_filename)
    filename = '/vsimem/test_tiff_write_jpegxl_alpha_distance_zero.tif'

    options = [
        'COMPRESS=JXL',
        'JXL_LOSSLESS=NO',
        'TILED=YES',
        'BLOCKXSIZE=512',
        'BLOCKYSIZE=512',
    ]
    gtiff_driver = gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER)
    gtiff_driver.CreateCopy(filename, src_ds, options=options)

    with gdal.Open(filename) as ds:
      ref_checksum = [ds.GetRasterBand(i + 1).Checksum() for i in range(4)]
    gdal.Unlink(filename)

    options = ['COMPRESS=JXL', 'JXL_LOSSLESS=NO']
    self.driver.CreateCopy(filename, src_ds, options=options)
    with gdal.Open(filename) as ds:
      result = [ds.GetRasterBand(i + 1).Checksum() for i in range(4)]
      self.assertEqual(result, ref_checksum)
    gdal.Unlink(filename)

  def test_cog_write_jpegxl_alpha_distance_zero(self):
    self.assertIn(
        'JXL_ALPHA_DISTANCE',
        self.driver.GetMetadata()['DMD_CREATIONOPTIONLIST'],
    )

    src_filename = gcore_util.GetTestFilePath('stefan_full_rgba.tif')

    filename = '/vsimem/test_tiff_write_jpegxl_alpha_distance_zero.tif'
    src_ds = gdal.Open(src_filename)
    options = ['COMPRESS=JXL', 'JXL_LOSSLESS=NO', 'JXL_ALPHA_DISTANCE=0']
    self.driver.CreateCopy(filename, src_ds, options=options)

    with gdal.Open(filename) as ds:
      self.assertEqual(
          float(ds.GetMetadataItem('JXL_ALPHA_DISTANCE', 'IMAGE_STRUCTURE')), 0
      )
      self.assertNotEqual(
          ds.GetRasterBand(1).Checksum(), src_ds.GetRasterBand(1).Checksum()
      )
      self.assertEqual(
          ds.GetRasterBand(4).Checksum(), src_ds.GetRasterBand(4).Checksum()
      )

    gdal.Unlink(filename)

  def test_cog_NBITS(self):
    mem_drv = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    src_ds = mem_drv.Create('', 1, 1)
    filename = '/vsimem/test_cog_NBITS.tif'
    self.driver.CreateCopy(filename, src_ds, options=['NBITS=7'])
    with gdal.Open(filename) as ds:
      self.assertEqual(
          ds.GetRasterBand(1).GetMetadataItem('NBITS', 'IMAGE_STRUCTURE'), '7'
      )

    gdal.Unlink(filename)

  def test_cog_copy_mdd(self):
    mem_drv = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
    src_ds = mem_drv.Create('', 1, 1)
    src_ds.SetMetadataItem('FOO', 'BAR')
    src_ds.SetMetadataItem('BAR', 'BAZ', 'OTHER_DOMAIN')
    src_ds.SetMetadataItem('should_not', 'be_copied', 'IMAGE_STRUCTURE')

    basename = '/vsimem/test_cog_copy_mdd'
    filename1 = basename + '1.tif'

    self.driver.CreateCopy(filename1, src_ds)

    with gdal.Open(filename1) as ds:
      self.assertEqual(
          set(ds.GetMetadataDomainList()),
          {'', 'IMAGE_STRUCTURE', 'DERIVED_SUBDATASETS'},
      )
      self.assertEqual(ds.GetMetadata_Dict(), {'FOO': 'BAR'})
      self.assertEqual(ds.GetMetadata_Dict('OTHER_DOMAIN'), {})
      self.assertEqual(
          ds.GetMetadata_Dict('IMAGE_STRUCTURE'),
          {
              'COMPRESSION': 'LZW',
              'INTERLEAVE': 'BAND',
              'LAYOUT': 'COG',
          },
      )
    gdal.Unlink(filename1)

    filename2 = basename + '2.tif'
    self.driver.CreateCopy(filename2, src_ds, options=['COPY_SRC_MDD=NO'])
    with gdal.Open(filename2) as ds:
      self.assertEqual(ds.GetMetadata_Dict(), {})
      self.assertEqual(ds.GetMetadata_Dict('OTHER_DOMAIN'), {})
    gdal.Unlink(filename2)

    filename3 = basename + '3.tif'
    self.driver.CreateCopy(filename3, src_ds, options=['COPY_SRC_MDD=YES'])
    with gdal.Open(filename3) as ds:
      self.assertEqual(
          set(ds.GetMetadataDomainList()),
          {'', 'IMAGE_STRUCTURE', 'DERIVED_SUBDATASETS', 'OTHER_DOMAIN'},
      )
      self.assertEqual(ds.GetMetadata_Dict(), {'FOO': 'BAR'})
      self.assertEqual(ds.GetMetadata_Dict('OTHER_DOMAIN'), {'BAR': 'BAZ'})
      self.assertEqual(
          ds.GetMetadata_Dict('IMAGE_STRUCTURE'),
          {
              'COMPRESSION': 'LZW',
              'INTERLEAVE': 'BAND',
              'LAYOUT': 'COG',
          },
      )
    gdal.Unlink(filename3)

    filename4 = basename + '4.tif'
    self.driver.CreateCopy(filename4, src_ds, options=['SRC_MDD=OTHER_DOMAIN'])
    with gdal.Open(filename4) as ds:
      self.assertEqual(ds.GetMetadata_Dict(), {})
      self.assertEqual(ds.GetMetadata_Dict('OTHER_DOMAIN'), {'BAR': 'BAZ'})
    gdal.Unlink(filename4)

    filename5 = basename + '5.tif'
    options = ['SRC_MDD=', 'SRC_MDD=OTHER_DOMAIN']
    self.driver.CreateCopy(filename5, src_ds, options=options)
    with gdal.Open(filename5) as ds:
      assert ds.GetMetadata_Dict() == {'FOO': 'BAR'}
      assert ds.GetMetadata_Dict('OTHER_DOMAIN') == {'BAR': 'BAZ'}
    gdal.Unlink(filename5)

  # TODO: b/328783691 - test_cog_stats

  # test_cog_mask_band_overviews does not work in google3.
  # gdal.Translate does not create temporary files even with this:
  #   gdal.config_option('GDAL_PAM_ENABLED', 'ON')

  # TODO: b/328783691 - test_cog_write_check_golden_file

  def test_cog_preserve_ALPHA_PREMULTIPLIED_on_copy(self):
    basename = '/vsimem/cog_preserve_ALPHA_PREMULTIPLIED_on_copy'
    filename = basename + '.tif'
    tif_driver = gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER)
    options = ['ALPHA=PREMULTIPLIED', 'PROFILE=BASELINE']
    dataset = tif_driver.Create(filename, 1, 1, 4, options=options)
    dataset.SetGeoTransform([500000, 1, 0, 4500000, 0, -1])

    srs = osr.SpatialReference()
    srs.ImportFromEPSG(32631)
    dataset.SetProjection(srs.ExportToWkt())

    out_filename = basename + '_out.tif'

    out_options = ['TILING_SCHEME=GoogleMapsCompatible']
    self.driver.CreateCopy(out_filename, dataset, options=out_options)

    with gdal.Open(out_filename) as ds:
      result = ds.GetRasterBand(4).GetMetadataItem('ALPHA', 'IMAGE_STRUCTURE')
      self.assertEqual(result, 'PREMULTIPLIED')

    self.driver.Delete(filename)
    self.driver.Delete(out_filename)

  def test_cog_write_interleave_tile(self):
    src_filename = gcore_util.GetTestFilePath('rgbsmall.tif')
    src = gdal.Open(src_filename)
    options = ['INTERLEAVE=TILE', 'BLOCKSIZE=32']

    filename = '/vsimem/cog_write_interleave_tile.tif'
    with gdal.quiet_errors():
      self.driver.CreateCopy(filename, src, options=options)

    ds = gdal.Open(filename)
    self.assertEqual(
        ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'), 'TILE'
    )
    self.assertEqual(ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'), 'COG')
    result = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]
    self.assertEqual(result, [21212, 21053, 21349])

    self.check_cog(filename)

    self.driver.Delete(filename)

  def test_cog_write_interleave_band(self):
    src_filename = gcore_util.GetTestFilePath('rgbsmall.tif')
    src = gdal.Open(src_filename)
    options = ['INTERLEAVE=BAND', 'BLOCKSIZE=32']

    filename = '/vsimem/cog_write_interleave_band.tif'
    with gdal.quiet_errors():
      self.driver.CreateCopy(filename, src, options=options)

    ds = gdal.Open(filename)
    self.assertEqual(
        ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'), 'BAND'
    )
    self.assertEqual(ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'), 'COG')
    result = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]
    self.assertEqual(result, [21212, 21053, 21349])

    self.check_cog(filename)

    self.driver.Delete(filename)

  def test_cog_write_interleave_tile_with_mask(self):
    src_filename = gcore_util.GetTestFilePath('stefan_full_rgba.tif')
    src = gdal.Translate(
        '', src_filename, options='-f MEM -b 1 -b 2 -b 3 -mask 4'
    )

    filename = '/vsimem/cog_write_interleave_tile_with_mask.tif'
    options = ['INTERLEAVE=TILE', 'BLOCKSIZE=32']
    with gdal.quiet_errors():
      self.driver.CreateCopy(filename, src, options=options)

    ds = gdal.Open(filename)
    self.assertEqual(
        ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'), 'TILE'
    )
    assert ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE') == 'COG'
    result = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]
    self.assertEqual(result, [12603, 58561, 36064])
    self.assertEqual(ds.GetRasterBand(1).GetMaskBand().Checksum(), 22499)

    self.check_cog(filename)

    # Check that the tiles are in the expected order in the file
    last_offset = 0
    for y in range(2):
      for x in range(2):
        for band in range(3):
          offset = int(
              ds.GetRasterBand(band + 1).GetMetadataItem(
                  f'BLOCK_OFFSET_{x}_{y}', 'TIFF'
              )
          )
          self.assertGreater(offset, last_offset)
          last_offset = offset
        offset = int(
            ds.GetRasterBand(1)
            .GetMaskBand()
            .GetMetadataItem(f'BLOCK_OFFSET_{x}_{y}', 'TIFF')
        )
        self.assertGreater(offset, last_offset)
        last_offset = offset

    self.driver.Delete(filename)

  def test_cog_write_interleave_tile_with_mask_and_ovr(self):
    filename1 = '/vsimem/cog_write_interleave_tile_with_mask_and_ovr_1.tif'
    src_filename = gcore_util.GetTestFilePath('stefan_full_rgba.tif')
    ds = gdal.Translate(
        filename1,
        src_filename,
        options='-b 1 -b 2 -b 3 -mask 4 -outsize 1024 0',
    )
    ds.BuildOverviews('NEAR', [2])
    ds.Close()

    ds = gdal.Open(filename1)
    expected_md = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]
    expected_md += [ds.GetRasterBand(1).GetMaskBand().Checksum()]
    expected_ovr_md = [
        ds.GetRasterBand(band + 1).GetOverview(0).Checksum()
        for band in range(3)
    ]
    expected_ovr_md += [
        ds.GetRasterBand(1).GetMaskBand().GetOverview(0).Checksum()
    ]

    filename2 = '/vsimem/cog_write_interleave_tile_with_mask_and_ovr_2.tif'

    options = ['INTERLEAVE=TILE', 'OVERVIEW_RESAMPLING=NEAREST']
    self.driver.CreateCopy(filename2, ds, options=options)

    ds = gdal.Open(filename2)
    self.assertEqual(
        ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'), 'TILE'
    )
    self.assertEqual(ds.GetMetadataItem('LAYOUT', 'IMAGE_STRUCTURE'), 'COG')

    self.check_cog(filename2)

    got_md = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]
    got_md += [ds.GetRasterBand(1).GetMaskBand().Checksum()]
    self.assertEqual(got_md, expected_md)
    got_ovr_md = [
        ds.GetRasterBand(band + 1).GetOverview(0).Checksum()
        for band in range(3)
    ]
    got_ovr_md += [ds.GetRasterBand(1).GetMaskBand().GetOverview(0).Checksum()]
    self.assertEqual(got_ovr_md, expected_ovr_md)

    self.driver.Delete(filename1)
    self.driver.Delete(filename2)

  # No vsicurl in google3 - test_cog_interleave_tile_or_band_vsicurl

  def test_cog_write_interleave_tile_jpeg(self):
    src_filename = gcore_util.GetTestFilePath('rgbsmall.tif')
    src = gdal.Open(src_filename)

    filename1 = '/vsimem/cog_write_interleave_tile_jpeg_1.tif'
    gtiff_drv = gdal.GetDriverByName(gdrivers_util.GTIFF_DRIVER)
    options = ['INTERLEAVE=BAND', 'COMPRESS=JPEG']
    gtiff_drv.CreateCopy(filename1, src, options=options)
    with gdal.Open(filename1) as ds:
      expected_md = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]

    filename2 = '/vsimem/cog_write_interleave_tile_jpeg_2.tif'
    options = ['INTERLEAVE=TILE', 'COMPRESS=JPEG']
    self.driver.CreateCopy(filename2, src, options=options)

    with gdal.Open(filename2) as ds:
      got_md = [ds.GetRasterBand(band + 1).Checksum() for band in range(3)]

    self.assertEqual(got_md, expected_md)

    self.driver.Delete(filename1)
    self.driver.Delete(filename2)

  def test_cog_write_interleave_tile_webp_error(self):
    src_filename = gcore_util.GetTestFilePath('rgbsmall.tif')
    src = gdal.Open(src_filename)
    filename = '/vsimem/cog_write_interleave_tile_webp_error.tif'

    message = 'COMPRESS=WEBP only supported for INTERLEAVE=PIXEL'
    options = ['INTERLEAVE=TILE', 'COMPRESS=WEBP']
    with self.assertRaisesRegex(RuntimeError, message):
      self.driver.CreateCopy(filename, src, options=options)


if __name__ == '__main__':
  googletest.main()
