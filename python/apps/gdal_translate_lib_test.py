# Copyright 2020 Google Inc. All Rights Reserved.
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
# Copyright (c) 2015, Faza Mahamood <fazamhd at gmail dot com>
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
"""Test gdal.Translate.

Command line is described here:

https://gdal.org/programs/gdal_translate.html

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/utilities/test_gdal_translate_lib.py

Issues:
- Skipped test_gdal_translate_lib_5: gif module not available.
- Skipped test_gdal_translate_lib_colorinterp: gdal.quiet_errors() not
available; GetColorInterpretation() returning GCI_Undefined instead of GCI_Alpha
- Skipped test_gdal_translate_lib_112: COG driver not available
- Skipped test_gdal_translate_lib_not_delete_shared_auxiliary_files: Shared file
DIM_foo.XML seems to be deleted
- Skipped test_gdal_translate_lib_coord_epoch_is_dynamic: `IsDynamic()` returns
false
- Skipped test_gdal_translate_lib_overview_level: overviewLevel not supported on
gdal.Translate
- Skipped test_gdal_translate_lib_no_input_band: Exception not raised when
raster has no input band
- Skipped test_gdal_translate_lib_scale_and_unscale_incompatible: Exception not
raised when -scale and -unscale used together
- Skipped test_gdal_translate_lib_dict_arguments: dict arguments are not parsed
- Skipped test_gdal_translate_dmo_option: domainMetadataOptions option not
supported
- Skipped test_gdal_translate_ovr_rpc: overviewLevel option not supported
"""
import os
import struct
import numpy
from osgeo import gdal
from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util


def get_src_ds_test_gdal_translate_lib_tr_non_nearest() -> gdal.Dataset:
  src_w = 5
  src_h = 3
  mem_driver = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER)
  src_ds = mem_driver.Create('', src_w, src_h)
  src_ds.SetGeoTransform([100, 10, 0, 1000, 0, -10])
  values = [100, 100, 200, 200, 10, 100, 100, 200, 200, 20, 30, 30, 30, 30, 30]
  data = struct.pack('B' * src_w * src_h, *values)
  src_ds.WriteRaster(0, 0, src_w, src_h, data)
  return src_ds


class GdalTranslateTest(gdrivers_util.DriverTestCase, parameterized.TestCase):
  _ext = '.tif'

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(gdrivers_util.GTIFF_DRIVER, self._ext)

  def testDefaultTranslate(self):
    # test_gdal_translate_lib_1
    expected_checksum = 4672
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    src = gdal.Open(inputpath)
    outputpath = '/vsimem/translate1.tif'

    with gdal.Translate(outputpath, src) as dst:
      self.assertEqual(expected_checksum, dst.GetRasterBand(1).Checksum())

    with gdal.Open(outputpath) as dst:
      self.assertEqual(expected_checksum, dst.GetRasterBand(1).Checksum())

    self.driver.Delete(outputpath)

  def testTestFormatOption(self):
    """This represents upstream test number: test_gdal_translate_lib_2."""

    def mycallback(pct, msg, user_data):
      del msg  # unused
      user_data[0] = pct
      return 1

    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test2.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    callback_data = [0]

    with gdal.Translate(
        dst_tif,
        src_ds,
        format=gdrivers_util.GTIFF_DRIVER,
        callback=mycallback,
        callback_data=callback_data,
    ) as ds:
      self.assertIsNotNone(ds)
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertEqual(callback_data[0], 1.0)

  def testOutputType(self):
    # test_gdal_translate_lib_3
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    src = gdal.Open(inputpath)
    outputpath = '/vsimem/translate3.tif'
    data_type = gdal.GDT_Int16

    with gdal.Translate(outputpath, src, outputType=data_type) as dst:
      self.assertIsNotNone(dst)

      self.assertEqual(data_type, dst.GetRasterBand(1).DataType)
      self.assertEqual(
          src.GetRasterBand(1).Checksum(), dst.GetRasterBand(1).Checksum()
      )

    self.driver.Delete(outputpath)

  def testBandList(self):
    # test_gdal_translate_lib_4
    inputpath = gcore_util.GetTestFilePath('rgbsmall.tif')
    src = gdal.Open(inputpath)
    outputpath = '/vsimem/translate4.tif'

    with gdal.Translate(outputpath, src, bandList=[2, 3, 1]) as dst:
      self.assertEqual(
          src.GetRasterBand(1).Checksum(), dst.GetRasterBand(3).Checksum()
      )
      self.assertEqual(
          src.GetRasterBand(2).Checksum(), dst.GetRasterBand(1).Checksum()
      )
      self.assertEqual(
          src.GetRasterBand(3).Checksum(), dst.GetRasterBand(2).Checksum()
      )

    self.driver.Delete(outputpath)

  # TODO(schwehr): test_gdal_translate_lib_5

  def testWidthHeight(self):
    # test_gdal_translate_lib_6
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    src = gdal.Open(inputpath)
    outputpath = '/vsimem/translate6.tif'
    width = 40
    height = 60

    with gdal.Translate(outputpath, src, width=width, height=height) as dst:
      self.assertEqual(28101, dst.GetRasterBand(1).Checksum())
      self.assertEqual(width, dst.RasterXSize)
      self.assertEqual(height, dst.RasterYSize)

    self.driver.Delete(outputpath)

  def testSizePct(self):
    """This represents upstream test number: test_gdal_translate_lib_7."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test7.tif')
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    src_ds = gdal.Open(inputpath)

    with gdal.Translate(dst_tif, src_ds, widthPct=200.0, heightPct=200.0) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 18784)

  def testOutputSRSandGCPs(self):
    """This represents upstream test number: test_gdal_translate_lib_8."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test8.tif')
    gcp_list = [
        gdal.GCP(440720.000, 3751320.000, 0, 0, 0),
        gdal.GCP(441920.000, 3751320.000, 0, 20, 0),
        gdal.GCP(441920.000, 3750120.000, 0, 20, 20),
        gdal.GCP(440720.000, 3750120.000, 0, 0, 20),
    ]
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    epsg = 'EPSG:26711'
    with gdal.Translate(dst_tif, src_ds, outputSRS=epsg, GCPs=gcp_list) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertLen(ds.GetGCPs(), 4)
      self.assertNotEqual(ds.GetGCPProjection().find('26711'), -1)

  def testNoData(self):
    """This represents upstream test number: test_gdal_translate_lib_9."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test9.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    with gdal.Translate(dst_tif, src_ds, noData=1) as ds:
      self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 1)

  def testSrcWin(self):
    """This represents upstream test number: test_gdal_translate_lib_10."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test10.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    with gdal.Translate(dst_tif, src_ds, srcWin=(0, 0, 1, 1)) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 2)

  def testProjWin(self):
    """This represents upstream test number: test_gdal_translate_lib_11."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test11.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    proj_win = [440720.000, 3751320.000, 441920.000, 3750120.000]

    with gdal.Translate(dst_tif, src_ds, projWin=proj_win) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertAlmostEqual(
          ds.GetGeoTransform(),
          gdal.Open(gcore_util.GetTestFilePath('byte.tif')).GetGeoTransform(),
          9,
      )

  def testOutBounds(self):
    """This represents upstream test number: test_gdal_translate_lib_12."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test12.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    bounds = [440720.000, 3751320.000, 441920.000, 3750120.000]

    with gdal.Translate(dst_tif, src_ds, outputBounds=bounds) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertAlmostEqual(
          ds.GetGeoTransform(),
          src_ds.GetGeoTransform(),
          9,
      )

  def testMetadataOptions(self):
    """This represents upstream test number: test_gdal_translate_lib_13."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test13.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    options = ['TIFFTAG_DOCUMENTNAME=test13']
    with gdal.Translate(dst_tif, src_ds, metadataOptions=options) as ds:
      md = ds.GetMetadata()
      self.assertIn('TIFFTAG_DOCUMENTNAME', md)

  def testMetadataOptionsStr(self):
    """This represents upstream test number: test_gdal_translate_lib_13a."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test13.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    with gdal.Translate(
        dst_tif,
        src_ds,
        metadataOptions='TIFFTAG_DOCUMENTNAME=test13',
    ) as ds:
      md = ds.GetMetadata()
      self.assertIn('TIFFTAG_DOCUMENTNAME', md)

  def testCreationOptions(self):
    """This represents upstream test number: test_gdal_translate_lib_14."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test14.tif')

    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    options = ['COMPRESS=LZW']
    with gdal.Translate(dst_tif, src_ds, creationOptions=options) as ds:
      md = ds.GetMetadata('IMAGE_STRUCTURE')
      self.assertIn('COMPRESSION', md)
      self.assertEqual(md['COMPRESSION'], 'LZW')

  def testSignedByteDeprecated(self):
    """This represents upstream test number: test_gdal_translate_lib_101."""

    dst_1 = '/vsimem/test_gdal_translate_lib_101.tif'
    dst_2 = '/vsimem/test_gdal_translate_lib_101_2.tif'
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    opts = ['PIXELTYPE=SIGNEDBYTE']

    # Causes this warning:
    #   Warning 1: Using PIXELTYPE=SIGNEDBYTE with Byte data type is deprecated
    #   (but still works). Using Int8 data type instead is now recommended.
    with gdal.quiet_warnings():
      with gdal.Translate(
          dst_1, src_ds, creationOptions=opts, noData=-128
      ) as ds, gdal.Translate(dst_2, ds, noData=-127) as ds2:
        band = ds.GetRasterBand(1)
        metadata = band.GetMetadataItem('PIXELTYPE', 'IMAGE_STRUCTURE')
        self.assertEqual(metadata, 'SIGNEDBYTE')
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), -128)
        self.assertEqual(ds2.GetRasterBand(1).GetNoDataValue(), -127)

    self.driver.Delete(dst_1)
    self.driver.Delete(dst_2)

  def testScale(self):
    """This represents upstream test number: test_gdal_translate_lib_102."""
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    ds = gdal.Translate(
        '',
        src_ds,
        format='MEM',
        scaleParams=[[0, 255, 0, 65535]],
        outputType=gdal.GDT_UInt16,
    )
    result = ds.GetRasterBand(1).ComputeRasterMinMax(False)
    approx_min, approx_max = ds.GetRasterBand(1).ComputeRasterMinMax(True)
    with gdal.Translate(
        '',
        ds,
        format='MEM',
        scaleParams=[[approx_min, approx_max]],
        outputType=gdal.GDT_Byte,
    ) as ds2:
      expected_stats = ds2.GetRasterBand(1).ComputeStatistics(False)
    with gdal.Translate(
        '', ds, format='MEM', scaleParams=[[]], outputType=gdal.GDT_Byte
    ) as ds2:
      stats = ds2.GetRasterBand(1).ComputeStatistics(False)

    self.assertEqual(result, (19018.0, 65535.0))
    self.assertAlmostEqual(stats, expected_stats, 3)

  def testIntegerSourcePixelBoundariesOnProjWinWithNearestNeighbour(self):
    """This represents upstream test: test_gdal_translate_lib_103."""
    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    with gdal.Translate(
        '',
        src_ds,
        format='MEM',
        projWin=[440730, 3751310, 441910, 3750140],
    ) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertAlmostEqual(ds.GetGeoTransform(), src_ds.GetGeoTransform(), 9)

  def testAnonymousVRT(self):
    """This represents upstream test: test_gdal_translate_lib_104."""

    src_ds = gdal.GetDriverByName('MEM').Create('', 2, 2)
    src_ds.GetRasterBand(1).Fill(255)

    with gdal.Translate('', src_ds, format='VRT', width=1, height=1) as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 3)

  def testGCPVRT(self):
    """This represents upstream test: test_gdal_translate_lib_gcp_vrt_path."""

    src_ds = gdal.Open(gcore_util.GetTestFilePath('gcps.vrt'))

    ds = gdal.Translate('', src_ds, format='MEM', metadataOptions=['FOO=BAR'])

    self.assertEqual(len(ds.GetGCPs()), len(src_ds.GetGCPs()))
    for i in range(len(src_ds.GetGCPs())):
      self.assertEqual(ds.GetGCPs()[i].GCPX, src_ds.GetGCPs()[i].GCPX)
      self.assertEqual(ds.GetGCPs()[i].GCPY, src_ds.GetGCPs()[i].GCPY)
      self.assertEqual(ds.GetGCPs()[i].GCPPixel, src_ds.GetGCPs()[i].GCPPixel)
      self.assertEqual(ds.GetGCPs()[i].GCPLine, src_ds.GetGCPs()[i].GCPLine)

  def testRPCVRT(self):
    """This represents upstream test: test_gdal_translate_lib_rcp_vrt_path."""
    src_ds = gdal.Open(gcore_util.GetTestFilePath('gcps.vrt'))

    ds = gdal.Translate('', src_ds, format='MEM', metadataOptions=['FOO=BAR'])
    self.assertEqual(ds.GetMetadata('RPC'), src_ds.GetMetadata('RPC'))

  def testGeoLocationVRT(self):
    """Represents upstream test_gdal_translate_lib_geolocation_vrt_path."""
    src_ds = gdal.Open(gcore_util.GetTestFilePath('sstgeo.vrt'))
    tmp_dir = self.create_tempdir().full_path
    output_path = os.path.join(tmp_dir, 'temp.vrt')

    with gdal.Translate(
        output_path,
        src_ds,
        format='VRT',
        metadataOptions=['FOO=BAR'],
    ) as ds:
      self.assertEqual(
          ds.GetMetadata('GEOLOCATION'), src_ds.GetMetadata('GEOLOCATION')
      )

  def testNoGCP(self):
    """This represents upstream test: test_gdal_translate_lib_110."""
    filepath = '/vsimem/test110.tif'

    src_ds = gdal.Open(gcore_util.GetTestFilePath('byte_gcp.tif'))
    with gdal.Translate(filepath, src_ds, nogcp='True') as ds:
      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertEmpty(ds.GetGCPs())

    self.driver.Delete(filepath)

  def testNoXMP(self):
    """This represents upstream test: test_gdal_translate_lib_111."""
    tmp_dir = self.create_tempdir().full_path
    dst_tif = os.path.join(tmp_dir, 'test111noxmp.tif')
    dst2_tif = os.path.join(tmp_dir, 'test111notcopied.tif')
    dst3_tif = os.path.join(tmp_dir, 'test111.tif')
    ds = gdal.Open(gcore_util.GetTestFilePath('byte_with_xmp.tif'))

    with gdal.Translate(dst_tif, ds, options='-noxmp') as new_ds:
      self.assertIsNone(new_ds.GetMetadata('xml:XMP'))

    # codepath if some other options are set is different, creating a VRTdataset
    self.assertIsNotNone(gdal.Translate(dst2_tif, ds, nogcp='True'))
    with  gdal.Open(dst2_tif) as new_ds:
      xmp = new_ds.GetMetadata('xml:XMP')
      self.assertIn('W5M0MpCehiHzreSzNTczkc9d', xmp[0])

    # normal codepath calling CreateCopy directly
    with gdal.Translate(dst3_tif, ds) as new_ds:
      xmp = new_ds.GetMetadata('xml:XMP')
      self.assertIn('W5M0MpCehiHzreSzNTczkc9d', xmp[0])

  def testGenerateOvr(self):
    """This represents upstream test: test_gdal_translate_lib_generate_ovr."""
    ovr_path = '/vsimem/foo.tif.ovr'
    self.driver.Create(ovr_path, 10, 10)

    with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
      with gdal.Translate(
          ovr_path,
          src_ds,
          resampleAlg=gdal.GRIORA_Average,
          format=gdrivers_util.GTIFF_DRIVER,
          width=10,
          height=10,
      ) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 1152)

  # TODO(schwehr): test_gdal_translate_lib_generate_ovr

  def testNonNearestCase1(self):
    """Upstream: test_gdal_translate_lib_tr_non_nearest_case_1."""
    with gdal.Translate(
        '',
        get_src_ds_test_gdal_translate_lib_tr_non_nearest(),
        resampleAlg=gdal.GRIORA_Average,
        format='MEM',
        xRes=20,
        yRes=20,
    ) as ds:
      self.assertEqual(ds.RasterXSize, 3)  # case where we round up
      self.assertEqual(ds.RasterYSize, 2)
      self.assertEqual(
          struct.unpack('B' * 6, ds.ReadRaster()), (100, 200, 15, 30, 30, 30)
      )

  def testNonNearestCase2(self):
    """Upstream: test_gdal_translate_lib_tr_non_nearest_case_2."""
    with gdal.Translate(
        '',
        get_src_ds_test_gdal_translate_lib_tr_non_nearest(),
        resampleAlg=gdal.GRIORA_Average,
        format='MEM',
        xRes=40,
        yRes=20,
    ) as ds:
      self.assertEqual(ds.RasterXSize, 1)  # case where we round down
      self.assertEqual(ds.RasterYSize, 2)
      self.assertEqual(struct.unpack('B' * 2, ds.ReadRaster()), (150, 30))

  def testNonNearestCase3(self):
    """Upstream: test_gdal_translate_lib_tr_non_nearest_case_3."""
    with gdal.Translate(
        '',
        get_src_ds_test_gdal_translate_lib_tr_non_nearest(),
        resampleAlg=gdal.GRIORA_Average,
        format='MEM',
        xRes=25,
        yRes=20,
    ) as ds:
      self.assertEqual(
          ds.RasterXSize, 2
      )  # case where src_w * src_res / dst_res is integer
      self.assertEqual(ds.RasterYSize, 2)
      self.assertEqual(
          struct.unpack('B' * 4, ds.ReadRaster()), (120, 126, 30, 30)
      )

  def testNonNearestCaseOverSampling(self):
    """Upstream: test_gdal_translate_lib_tr_non_nearest_oversampling."""
    with gdal.Translate(
        '',
        get_src_ds_test_gdal_translate_lib_tr_non_nearest(),
        resampleAlg=gdal.GRIORA_Bilinear,
        format='MEM',
        xRes=4,
        yRes=10,
    ) as ds:
      self.assertEqual(ds.RasterXSize, 13)
      self.assertEqual(ds.RasterYSize, 3)
      for n in struct.unpack('B' * 13 * 3, ds.ReadRaster()):
        self.assertNotEqual(n, 0)

  def testPreserveBlockSize(self):
    """Upstream: test_gdal_translate_lib_preserve_block_size."""
    filepath = '/vsimem/testPreserveBlockSize.tif'
    options = ['TILED=YES', 'BLOCKXSIZE=32', 'BLOCKYSIZE=64']
    src_ds = self.driver.Create(filepath, 256, 256, 1, options=options)

    ds_create_copy = gdal.Translate('', src_ds, format='VRT')
    ds_gdal_translate = gdal.Translate(
        '', src_ds, format='VRT', metadataOptions=['FOO=BAR']
    )

    self.assertEqual(ds_create_copy.GetRasterBand(1).GetBlockSize(), [32, 64])
    self.assertEqual(
        ds_gdal_translate.GetRasterBand(1).GetBlockSize(), [32, 64]
    )

    self.driver.Delete(filepath)

  @parameterized.named_parameters(
      ('nearest_neighbour', gdal.GRIORA_NearestNeighbour, 'near'),
      ('cubic', gdal.GRIORA_Cubic, 'cubic'),
      ('cubic_spline', gdal.GRIORA_CubicSpline, 'cubicspline'),
      ('lanczos', gdal.GRIORA_Lanczos, 'lanczos'),
      ('average', gdal.GRIORA_Average, 'average'),
      ('rms', gdal.GRIORA_RMS, 'rms'),
      ('mode', gdal.GRIORA_Mode, 'mode'),
      ('gauss', gdal.GRIORA_Gauss, 'gauss'),
  )
  def testResamplingMethods(self, resample_alg, resample_alg_str):
    """Upstream test: test_gdal_translate_lib_resampling_methods."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    option_list = gdal.TranslateOptions(
        resampleAlg=resample_alg, options='__RETURN_OPTION_LIST__'
    )

    self.assertSameElements(option_list, ['-r', resample_alg_str])
    self.assertIsNotNone(
        gdal.Translate(
            '',
            ds,
            format='MEM',
            width=2,
            height=2,
            resampleAlg=resample_alg,
        )
    )

  def testNearestNeighbor(self):
    inputpath = '/vsimem/nearest_src.tif'
    outputpath = '/vsimem/nearest_dst.tif'
    src_width = 2
    src_height = 3
    num_bands = 1
    with self.driver.Create(
        inputpath, src_width, src_height, num_bands, gdal.GDT_Int32
    ) as src:
      src_data = numpy.array([[10, 20], [30, 40], [50, 60]], dtype=numpy.int8)
      src.GetRasterBand(1).WriteArray(src_data)
      dst_width = 4
      dst_height = 5
      with gdal.Translate(
          outputpath,
          src,
          width=dst_width,
          height=dst_height,
          resampleAlg=gdal.GRA_NearestNeighbour,
      ) as dst:
        result = dst.GetRasterBand(1).ReadAsArray()
        expected = numpy.array(
            [
                [10, 10, 20, 20],
                [10, 10, 20, 20],
                [30, 30, 40, 40],
                [50, 50, 60, 60],
                [50, 50, 60, 60],
            ],
            dtype=numpy.int8,
        )
        numpy.testing.assert_array_equal(result, expected)

    self.driver.Delete(inputpath)
    self.driver.Delete(outputpath)

  def testBilinear(self):
    inputpath = '/vsimem/bilinear_src.tif'
    outputpath = '/vsimem/bilinear_dst.tif'
    src_width = 2
    src_height = 3
    num_bands = 1
    with self.driver.Create(
        inputpath, src_width, src_height, num_bands, gdal.GDT_Int32
    ) as src:
      src_data = numpy.array([[10, 20], [30, 40], [50, 60]], dtype=numpy.int32)
      src.GetRasterBand(1).WriteArray(src_data)
      dst_width = 4
      dst_height = 5
      dst = gdal.Translate(
          outputpath,
          src,
          width=dst_width,
          height=dst_height,
          resampleAlg=gdal.GRA_Bilinear,
      )
      result = dst.GetRasterBand(1).ReadAsArray()
      expected = numpy.array(
          [
              [10, 13, 18, 20],
              [18, 20, 26, 28],
              [30, 33, 38, 40],
              [42, 45, 50, 52],
              [50, 53, 58, 60],
          ],
          dtype=numpy.int8,
      )
      numpy.testing.assert_array_equal(result, expected)

    self.driver.Delete(inputpath)
    self.driver.Delete(outputpath)


if __name__ == '__main__':
  googletest.main()
