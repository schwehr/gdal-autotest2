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
# Copyright (c) 2003, Frank Warmerdam <warmerdam@pobox.com>
# Copyright (c) 2008-2013, Even Rouault <even dot rouault at spatialys.com>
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


"""Test geotiff writing.

Format is described here:

https://gdal.org/drivers/raster/gtiff.html

Rewrite of tiff_write.py:

https://github.com/OSGeo/gdal/blob/master/autotest/gcore/tiff_write.py

See also:

https://github.com/OSGeo/gdal/blob/master/autotest/gcore/gtiff_write.py

Issues:
- Partially tested test_tiff_write_15: Metadata file is not written
- Partially tested test_tiff_write_16: Metadata file is not written
- Skipped test_tiff_write_33: Metadata file is not written
- Skipped test_tiff_write_34: Metadata file is not written
"""

from collections.abc import Iterator
import contextlib
import math
import os
import pathlib
import struct
from unittest import mock
import numpy as np
from osgeo import gdal
from osgeo import osr
from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python import gdaltest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util
from google3.third_party.gdal.swig.python.samples import validate_cloud_optimized_geotiff

DRIVER = gdrivers_util.GTIFF_DRIVER
EXT = '.tif'


class TiffWriteTest(gdrivers_util.DriverTestCase, parameterized.TestCase):

  def CheckRPCsEqual(self, md1: dict[str, str], md2: dict[str, str]):
    """Compare two RPC metadata."""
    simple_fields = [
        'LINE_OFF',
        'SAMP_OFF',
        'LAT_OFF',
        'LONG_OFF',
        'HEIGHT_OFF',
        'LINE_SCALE',
        'SAMP_SCALE',
        'LAT_SCALE',
        'LONG_SCALE',
        'HEIGHT_SCALE',
    ]
    coef_fields = [
        'LINE_NUM_COEFF',
        'LINE_DEN_COEFF',
        'SAMP_NUM_COEFF',
        'SAMP_DEN_COEFF',
    ]
    for sf in simple_fields:
      self.assertIn(sf, md1)
      self.assertIn(sf, md2)
      self.assertAlmostEqual(float(md1[sf]), float(md2[sf]))
    for cf in coef_fields:
      list1 = md1[cf].split()
      list2 = md2[cf].split()
      self.assertLen(list1, 20)
      self.assertLen(list2, 20)
      for i in range(20):
        self.assertAlmostEqual(float(list1[i]), float(list2[i]))

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)
    self.driver = gdal.GetDriverByName(DRIVER)
    cache_max = gdal.GetCacheMax()
    self.addCleanup(gdal.SetCacheMax, cache_max)

  def _vsimem_dir(self, name: str) -> str:
    vsi_dir = f'/vsimem/tiff_write_test/{name}'
    self.enter_context(gcore_util.VsimemCleanupDir(vsi_dir))
    return vsi_dir

  @contextlib.contextmanager
  def _exceptions_enabled(self) -> Iterator[None]:
    with gdal.ExceptionMgr(), osr.ExceptionMgr():
      yield

  @contextlib.contextmanager
  def _capture_errors(self) -> Iterator[list[tuple[int, int, str]]]:
    errors: list[tuple[int, int, str]] = []

    def handler(err_class: int, err_no: int, err_msg: str) -> None:
      errors.append((err_class, err_no, err_msg))

    gdal.PushErrorHandler(handler)
    try:
      yield errors
    finally:
      gdal.PopErrorHandler()

  def _create_paletted_tiff(self, path: str) -> None:
    ct = gdal.ColorTable()
    for idx in range(256):
      ct.SetColorEntry(idx, (idx, idx, idx, 255))
    with self.driver.Create(
        path, 20, 20, 1, gdal.GDT_Byte, options=['PHOTOMETRIC=PALETTE']
    ) as ds:
      band = ds.GetRasterBand(1)
      band.SetRasterColorTable(ct)
      band.WriteArray((np.arange(400) % 256).astype(np.uint8).reshape(20, 20))

  def _check_libtiff_at_least(self, major: int, minor: int, micro: int) -> bool:
    libtiff_ver = self.driver.GetMetadataItem('LIBTIFF') or ''
    if libtiff_ver == 'INTERNAL':
      return True
    prefix = 'LIBTIFF, Version '
    if not libtiff_ver.startswith(prefix):
      return False
    ver_str = libtiff_ver[len(prefix) :].split('\n', 1)[0].strip()
    parts = tuple(int(p) for p in ver_str.split('.')[:3])
    return parts >= (major, minor, micro)

  def _assert_cog(self, filename: str, check_tiled: bool = False) -> None:
    with self._exceptions_enabled(), gdal.Open(filename) as ds:
      self.assertEqual(ds.GetDriver().ShortName, 'GTiff')
      warnings, errors, _ = validate_cloud_optimized_geotiff.validate(
          ds, check_tiled=check_tiled, full_check=True
      )
    self.assertEmpty(errors)
    self.assertEmpty(warnings)

  def _require_sparse_files(self, path: pathlib.Path) -> None:
    if gdal.VSISupportsSparseFiles(str(path)) == 0:
      self.skipTest('Filesystem does not support sparse files')

  def testDriver(self):
    # test_tiff_write_1
    self.assertIsNotNone(self.driver)
    metadata = self.driver.GetMetadata()
    self.assertEqual('image/tiff', metadata['DMD_MIMETYPE'])

  def testCreateSimpleFileByCopyingExisting(self):
    """This represents upstream test: test_tiff_write_2."""

    inputpath = gcore_util.GetTestFilePath('cfloat64.tif')
    src_ds = gdal.Open(inputpath)
    tmp_path = '/vsimem/test_2.tif'
    new_ds = self.driver.CreateCopy(tmp_path, src_ds)

    with self.subTest('checksum'):
      bnd = new_ds.GetRasterBand(1)

      self.assertEqual(bnd.Checksum(), 5028)
      bnd = None
      new_ds = None

    with self.subTest('minmax'):
      new_ds = gdal.Open(tmp_path)
      bnd = new_ds.GetRasterBand(1)

      self.assertEqual(bnd.Checksum(), 5028)
      self.assertEqual(
          bnd.ComputeRasterMinMax(),
          (
              74.0,
              255.0,
          ),
      )
      bnd = None
      new_ds = None

    self.driver.Delete(tmp_path)

  def testCreateSimpleFileByCopyingExistingWithOptions(self):
    """This represents upstream test: test_tiff_write_3."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    tmp_path = '/vsimem/test_3.tif'

    src_ds = gdal.Open(inputpath)
    options = ['TILED=YES', 'BLOCKXSIZE=32', 'BLOCKYSIZE=32']
    new_ds = self.driver.CreateCopy(tmp_path, src_ds, options=options)
    bnd = new_ds.GetRasterBand(1)

    self.assertEqual(bnd.Checksum(), 50054)
    bnd = None
    new_ds = None
    self.driver.Delete(tmp_path)

  def testTiledFile(self):
    """This represents upstream test: test_tiff_write_4."""

    tmp_file_path = '/vsimem/test_4.tif'
    options = ['TILED=YES', 'BLOCKXSIZE=32', 'BLOCKYSIZE=32']

    new_ds = self.driver.Create(
        tmp_file_path, 40, 50, 3, gdal.GDT_Byte, options
    )

    with self.subTest('with default'):
      data_red = np.zeros((50, 40), dtype=np.uint8)
      data_green = np.zeros((50, 40), dtype=np.uint8)
      data_blue = np.zeros((50, 40), dtype=np.uint8)
      for y in range(50):
        for x in range(40):
          data_red[y][x] = x
          data_green[y][x] = y
          data_blue[y][x] = x + y
      new_ds.GetRasterBand(1).WriteArray(data_red)
      new_ds.GetRasterBand(2).WriteArray(data_green)
      new_ds.GetRasterBand(3).WriteArray(data_blue)
      gt = (0.0, 1.0, 0.0, 50.0, 0.0, -1.0)
      new_ds.SetGeoTransform(gt)

      self.assertEqual(new_ds.GetRasterBand(1).Checksum(), 21577)
      self.assertEqual(new_ds.GetRasterBand(2).Checksum(), 20950)
      self.assertEqual(new_ds.GetRasterBand(3).Checksum(), 23730)
      self.assertEqual(gt, new_ds.GetGeoTransform())

    with self.subTest('with metadata'):
      new_ds.SetMetadata({'TEST_KEY': 'TestValue <>'})
      new_ds = None
      new_ds = gdal.Open(tmp_file_path)

      self.assertEqual(new_ds.GetRasterBand(1).Checksum(), 21577)
      self.assertEqual(new_ds.GetRasterBand(2).Checksum(), 20950)
      self.assertEqual(new_ds.GetRasterBand(3).Checksum(), 23730)
      self.assertEqual(new_ds.GetGeoTransform(), gt)
      self.assertIsNone(new_ds.GetRasterBand(1).GetNoDataValue())
      self.assertEqual(new_ds.GetMetadata()['TEST_KEY'], 'TestValue <>')
      new_ds = None

    self.driver.Delete('/vsimem/test_4.tif')

  def testWriteMetadata(self):
    filename = '/vsimem/metadata.tif'
    width = 1
    height = 2
    num_bands = 1
    key = 'TEST_KEY'
    value = 'TestValue'

    dst = self.driver.Create(filename, width, height, num_bands, gdal.GDT_Byte)
    data = np.zeros((height, width))
    dst.GetRasterBand(1).WriteArray(data)
    dst.SetMetadata({key: value})
    dst = None

    src = gdal.Open(filename)
    # Ensure no sidecars are being used.  e.g. aux.xml
    self.assertEqual([filename], src.GetFileList())
    metadata = src.GetMetadata()
    self.assertEqual(value, metadata[key])

    self.driver.Delete(filename)

  def testWriteFileWithGCPs(self):
    """This represents upstream test: test_tiff_write_5."""
    inputpath = gcore_util.GetTestFilePath('gcps.vrt')
    tmp_file_path = '/vsimem/test_5.tif'
    src_ds = gdal.Open(inputpath)
    new_ds = self.driver.CreateCopy(tmp_file_path, src_ds)

    self.assertNotEqual(
        new_ds.GetGCPProjection().find('AUTHORITY["EPSG","26711"]'), -1
    )
    gcps = new_ds.GetGCPs()
    self.assertLen(gcps, 4)
    new_ds = None
    self.driver.Delete(tmp_file_path)

    new_ds = self.driver.Create(tmp_file_path, 10, 10, 1)
    new_ds.SetGCPs(gcps, src_ds.GetGCPProjection())
    new_ds = None

    new_ds = gdal.Open(tmp_file_path)
    gcps = new_ds.GetGCPs()
    self.assertLen(gcps, 4)
    new_ds = None

    self.driver.Delete(tmp_file_path)

  def testMixtureOfReadingAndWritingOnDeflateFile(self):
    """This represents upstream test: test_tiff_write_6."""

    tmp_file_path = '/vsimem/test_6.tif'
    options = [
        'TILED=YES',
        'BLOCKXSIZE=32',
        'BLOCKYSIZE=32',
        'COMPRESS=DEFLATE',
        'PREDICTOR=2',
    ]
    ds = self.driver.Create(tmp_file_path, 200, 200, 1, gdal.GDT_Byte, options)
    buf = b''.join(struct.pack('B', v) for v in range(32)) * 32
    ds.WriteRaster(0, 0, 32, 32, buf, buf_type=gdal.GDT_Byte)
    ds.FlushCache()
    ds.WriteRaster(32, 0, 32, 32, buf, buf_type=gdal.GDT_Byte)
    ds.FlushCache()
    buf_read = ds.ReadRaster(0, 0, 32, 32, buf_type=gdal.GDT_Byte)

    self.assertEqual(buf_read, buf)
    ds = None
    ds = gdal.Open(tmp_file_path)
    self.assertEqual(
        ds.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'), 'DEFLATE'
    )
    self.assertEqual(ds.GetMetadataItem('PREDICTOR', 'IMAGE_STRUCTURE'), '2')
    ds = None

    self.driver.Delete(tmp_file_path)

  def testMixtureOfReadingAndWritingOnLZWFile(self):
    """This represents upstream test: test_tiff_write_7."""

    tmp_file_path = '/vsimem/test_7.tif'
    options = ['TILED=YES', 'COMPRESS=LZW', 'PREDICTOR=2']
    ds = self.driver.Create(tmp_file_path, 200, 200, 1, gdal.GDT_Byte, options)
    # make a 32x32 byte buffer
    buf = b''.join(struct.pack('B', v) for v in range(32)) * 32
    ds.WriteRaster(0, 0, 32, 32, buf, buf_type=gdal.GDT_Byte)
    ds.FlushCache()
    ds.WriteRaster(32, 0, 32, 32, buf, buf_type=gdal.GDT_Byte)
    ds.FlushCache()
    buf_read = ds.ReadRaster(0, 0, 32, 32, buf_type=gdal.GDT_Byte)

    self.assertEqual(buf_read, buf)
    ds = None
    self.driver.Delete(tmp_file_path)

  def testMixtureOfReadingAndWritingOnPACKBITSFile(self):
    """This represents upstream test: test_tiff_write_8."""

    tmp_file_path = '/vsimem/test_8.tif'
    options = [
        'TILED=YES',
        'BLOCKXSIZE=32',
        'BLOCKYSIZE=32',
        'COMPRESS=PACKBITS',
    ]
    ds = self.driver.Create(tmp_file_path, 200, 200, 1, gdal.GDT_Byte, options)
    # make a 32x32 byte buffer
    buf = b''.join(struct.pack('B', v) for v in range(32)) * 32
    ds.WriteRaster(0, 0, 32, 32, buf, buf_type=gdal.GDT_Byte)
    ds.FlushCache()
    ds.WriteRaster(32, 0, 32, 32, buf, buf_type=gdal.GDT_Byte)
    ds.FlushCache()
    buf_read = ds.ReadRaster(0, 0, 32, 32, buf_type=gdal.GDT_Byte)

    self.assertEqual(buf_read, buf)
    ds = None
    self.driver.Delete(tmp_file_path)

  def testCreateCopy(self):
    """This represents upstream test: test_tiff_write_9."""

    tmp_file_path = '/vsimem/test_9.tif'
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    src_ds = gdal.Open(inputpath)
    new_ds = self.driver.CreateCopy(tmp_file_path, src_ds, options=['NBITS=5'])
    new_ds = None

    new_ds = gdal.Open(tmp_file_path)

    bnd = new_ds.GetRasterBand(1)
    self.assertEqual(bnd.Checksum(), 5287)
    bnd = None
    new_ds = None
    self.driver.Delete(tmp_file_path)

  def testWithBandInterleavingAndOddSize(self):
    """This represents upstream test: test_tiff_write_10."""

    inputpath = gcore_util.GetTestFilePath('oddsize_1bit2b.tif')
    options = ['NBITS=1', 'INTERLEAVE=BAND']
    src_ds = gdal.OpenEx(inputpath, gdal.OF_RASTER, open_options=options)
    xsize = src_ds.RasterXSize
    ysize = src_ds.RasterYSize
    src_img = src_ds.GetRasterBand(2).ReadRaster(0, 0, xsize, ysize)
    new_filename = os.path.join(
        self.create_tempdir().full_path, os.path.basename(inputpath) + '.tst'
    )

    new_ds = self.driver.Create(
        new_filename,
        xsize,
        ysize,
        2,
        src_ds.GetRasterBand(2).DataType,
        options=options,
    )

    self.assertIsNotNone(new_ds)
    src_ds = None
    for band in range(1, 3):
      self.assertIsNotNone(
          new_ds.GetRasterBand(band).WriteRaster(0, 0, xsize, ysize, src_img)
      )
    for band in range(1, 3):
      self.assertEqual(new_ds.GetRasterBand(band).Checksum(), 5918)
    new_ds = None
    new_ds = gdal.Open(new_filename)
    self.assertIsNotNone(new_ds)
    for band in range(1, 3):
      self.assertEqual(new_ds.GetRasterBand(band).Checksum(), 5918)
    new_ds = None
    self.driver.Delete(new_filename)

  def testSimple1BitFile(self):
    """This represents upstream test: test_tiff_write_11."""

    inputpath = gcore_util.GetTestFilePath('oddsize1bit.tif')

    self.CheckOpen(inputpath)
    self.CheckCreateCopy(
        options=['NBITS=1', 'COMPRESS=CCITTFAX4'], checksums=[5918]
    )

  def testReadJPEGCompressedYCbCrSubsampledImage(self):
    """This represents upstream test: test_tiff_write_12."""

    inputpath = gcore_util.GetTestFilePath('sasha.tif')

    ds = gdal.Open(inputpath)

    cs = ds.GetRasterBand(3).Checksum()
    self.assertIn(cs, [31952, 30145])

  def testJPEGCompressedYCbCrSubsampledImage(self):
    """This represents upstream test: test_tiff_write_13."""

    inputpath = gcore_util.GetTestFilePath('sasha.tif')
    tmp_filename = os.path.join(
        self.create_tempdir().full_path, os.path.basename(inputpath) + '.tif'
    )
    src_ds = gdal.Open(inputpath)

    self.driver.CreateCopy(
        tmp_filename,
        src_ds,
        options=[
            'PROFILE=BASELINE',
            'TILED=YES',
            'COMPRESS=JPEG',
            'PHOTOMETRIC=YCBCR',
            'JPEG_QUALITY=31',
        ],
    )
    ds = gdal.Open(tmp_filename)
    cs = ds.GetRasterBand(3).Checksum()
    ds = None  # pylint: disable=unused-variable

    size = os.stat(tmp_filename).st_size
    self.driver.Delete(tmp_filename)
    self.assertIn(
        cs,
        [
            14135,  # libjpeg 9e
            14445,
            16612,
            17347,
        ],
    )
    md = self.driver.GetMetadata()
    if md['LIBTIFF'] == 'INTERNAL':
      # 22816 with libjpeg-6b or libjpeg-turbo
      # 22828 with libjpeg-9d
      self.assertLess(size, 22828)

  def testCreatingInMemoryCopy(self):
    """This represents upstream test: test_tiff_write_14."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    self.CheckOpen(inputpath)
    self.CheckCreateCopy(checksums=[4672], vsimem=True)

  def testRestrictedMetadata(self):
    """This represents upstream test: test_tiff_write_15."""

    inputpath = gcore_util.GetTestFilePath('byte.vrt')
    tmp_filename = os.path.join(self.create_tempdir().full_path, 'tw_15.tif')

    with self.subTest('write metadata'):
      ds_in = gdal.Open(inputpath)

      ds = self.driver.CreateCopy(
          tmp_filename, ds_in, options=['PROFILE=BASELINE']
      )

      ds_in = None
      ds = None
      ds = gdal.Open(tmp_filename)
      md = ds.GetMetadata()
      # self.assertIn('test' , md)
      md = ds.GetRasterBand(1).GetMetadata()
      # self.assertIn('testBand', md)
      ds = None

    with self.subTest('to BASELINE file'):
      gdal.Unlink(tmp_filename + '.aux.xml')

      ds = gdal.Open(tmp_filename)

      self.assertEqual(
          ds.GetGeoTransform(),
          (
              0.0,
              1.0,
              0.0,
              0.0,
              0.0,
              1.0,
          ),
      )
      md = ds.GetMetadata()
      self.assertNotIn('test', md)
      md = ds.GetRasterBand(1).GetMetadata()
      self.assertNotIn('testBand', md)
      ds = None

    self.driver.Delete(tmp_filename)

  def testRestrictedMetadataWithCreate(self):
    """This represents upstream test: test_tiff_write_16."""

    inputpath = gcore_util.GetTestFilePath('byte.vrt')
    tmp_filename = os.path.join(self.create_tempdir().full_path, 'tw_16.tif')

    ds_in = gdal.Open(inputpath)
    ds = self.driver.Create(
        tmp_filename, 20, 20, gdal.GDT_Byte, options=['PROFILE=BASELINE']
    )
    ds.SetMetadata({'test': 'testvalue'})
    ds.GetRasterBand(1).SetMetadata({'testBand': 'testvalueBand'})
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)
    ds.SetSpatialRef(srs)
    ds.SetGeoTransform((10, 5, 0, 30, 0, -5))
    data = ds_in.ReadRaster(0, 0, 20, 20)
    ds.WriteRaster(0, 0, 20, 20, data)
    ds_in = None
    ds = None

    # with self.subTest('write metadata'):
    #   tmp_filename_with_aux = os.path.join(
    #       os.path.dirname(tmp_filename), 'tw_16.tif.aux.xml'
    #   )
    #   self.assertIsNotNone(gdal.VSIStatL(tmp_filename_with_aux))
    #   ds = gdal.Open(tmp_filename)
    #   self.assertEqual(ds.GetGeoTransform(), (10, 5, 0, 30, 0, -5))
    #   self.assertIsNotNone(ds.GetSpatialRef())
    #   self.assertEqual(ds.GetSpatialRef().GetAuthorityCode(None), '4326')

    #   md = ds.GetMetadata()
    #   self.assertIn('test', md)
    #   md = ds.GetRasterBand(1).GetMetadata()
    #   self.assertIn('testBand', md)

    #   ds = None
    #   gdal.Unlink(tmp_filename_with_aux)

    with self.subTest('to BASELINE file'):
      ds = gdal.Open(tmp_filename)

      self.assertEqual(
          ds.GetGeoTransform(),
          (
              0.0,
              1.0,
              0.0,
              0.0,
              0.0,
              1.0,
          ),
      )
      self.assertIsNone(ds.GetSpatialRef())
      md = ds.GetMetadata()
      self.assertNotIn('test', md)
      md = ds.GetRasterBand(1).GetMetadata()
      self.assertNotIn('testBand', md)
      ds = None

    self.driver.Delete(tmp_filename)

  def testWriteTiffWithRPCTag(self):
    """This represents upstream test: test_tiff_write_17."""

    # Translate RPC controlled data to GeoTIFF.
    inputpath = gcore_util.GetTestFilePath('rpc.vrt')
    tmpfilename = '/vsimem/tiff_write_17.tif'
    ds_in = gdal.Open(inputpath)
    rpc_md = ds_in.GetMetadata('RPC')
    ds = self.driver.CreateCopy(tmpfilename, ds_in)
    ds_in = None
    ds = None

    self.assertFalse(gdal.VSIStatL(tmpfilename + '.aux.xml'))
    self.assertFalse(gdal.VSIStatL(tmpfilename + '.RPB'))
    self.assertFalse(gdal.VSIStatL(tmpfilename + '_RPC.TXT'))

    with self.subTest('check intact'):
      ds = gdal.Open(tmpfilename)

      self.CheckRPCsEqual(ds.GetMetadata('RPC'), rpc_md)

      ds = None

    with self.subTest('check modified'):
      modified_rpc = rpc_md.copy()
      modified_rpc['LINE_OFF'] = '123456'

      ds = gdal.Open(tmpfilename, gdal.GA_Update)
      ds.SetMetadata(modified_rpc, 'RPC')
      ds = None
      ds = gdal.Open(tmpfilename)

      self.CheckRPCsEqual(ds.GetMetadata('RPC'), modified_rpc)
      ds = None

    with self.subTest('check unset'):
      ds = gdal.Open(tmpfilename, gdal.GA_Update)

      ds.SetMetadata(None, 'RPC')
      ds = None
      ds = gdal.Open(tmpfilename)

      self.assertFalse(ds.GetMetadata('RPC'))
      ds = None

    self.driver.Delete(tmpfilename)

  def testWriteTiffWithRPCTagWithDisableReaddirOnOpen(self):
    """This represents upstream test: test_tiff_write_17_disable_readdir."""

    with gdaltest.config_option('GDAL_DISABLE_READDIR_ON_OPEN', 'TRUE'):
      self.testWriteTiffWithRPCTag()

  def testWriteTiffWithRPBAndIMD(self):
    """This represents upstream test: test_tiff_write_18."""

    inputpath = gcore_util.GetTestFilePath('rpc.vrt')
    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'tw_18.tif')
    rpb_filename = os.path.join(tmpdir, 'tw_18.RPB')
    imd_filename = os.path.join(tmpdir, 'tw_18.IMD')
    txt_filename = os.path.join(tmpdir, 'tw_18_RPC.TXT')
    ds_in = gdal.Open(inputpath)
    rpc_md = ds_in.GetMetadata('RPC')

    self.driver.CreateCopy(tmp_filename, ds_in, options=['PROFILE=BASELINE'])

    self.assertFalse(gdal.VSIStatL(tmp_filename + '.aux.xml'))
    self.assertTrue(gdal.VSIStatL(rpb_filename))
    self.assertTrue(gdal.VSIStatL(imd_filename))
    self.assertFalse(gdal.VSIStatL(txt_filename))

    ds = gdal.Open(tmp_filename)
    self.CheckRPCsEqual(ds.GetMetadata('RPC'), rpc_md)
    imd_md = ds.GetMetadata('IMD')
    self.assertEqual(imd_md['version'], '"R"')
    self.assertEqual(imd_md['numColumns'], '30324')
    self.assertEqual(imd_md['IMAGE_1.sunEl'], '39.7')
    ds = None

    ds = gdal.Open(tmp_filename)
    self.assertEqual(ds.GetMetadataItem('LINE_OFF', 'RPC'), '16201')
    self.assertEqual(ds.GetMetadataItem('version', 'IMD'), '"R"')
    ds = None
    self.driver.Delete(tmp_filename)

    self.assertFalse(gdal.VSIStatL(rpb_filename))
    self.assertFalse(gdal.VSIStatL(imd_filename))

    self.driver.CreateCopy(tmp_filename, ds_in, options=['PROFILE=BASELINE'])
    ds = gdal.Open(tmp_filename, gdal.GA_Update)
    ds.SetMetadata(None, 'RPC')
    ds = None
    self.assertFalse(os.path.exists(rpb_filename))
    self.driver.Delete(tmp_filename)

  def testWritingIMDWithSpaceInValues(self):
    """This represents upstream test: test_tiff_write_imd_with_space_in_values."""

    ds = gdal.GetDriverByName('GTiff').Create('/vsimem/out.tif', 1, 1)
    ds.SetMetadataItem('foo.key', 'value with space', 'IMD')
    ds.SetMetadataItem('foo.key2', 'value with " double quote', 'IMD')
    ds.SetMetadataItem('foo.key3', "value with ' single quote", 'IMD')
    ds.SetMetadataItem(
        'foo.key4', """value with " double and ' single quote""", 'IMD'
    )
    ds.SetMetadataItem('foo.key5', 'value_with_;', 'IMD')
    ds.SetMetadataItem('foo.key6', 'regular_value', 'IMD')
    ds = None

    data = gcore_util.vsi_read_file_as_bytes('/vsimem/out.IMD', max_size=1000)

    gdal.GetDriverByName('GTiff').Delete('/vsimem/out.tif')

    self.assertEqual(
        data,
        b'BEGIN_GROUP = foo\n\tkey = "value with space";\n\tkey2 = \'value'
        b' with " double quote\';\n\tkey3 = "value with \' single'
        b" quote\";\n\tkey4 = \"value with '' double and ' single"
        b' quote";\n\tkey5 = "value_with_;";\n\tkey6 ='
        b' regular_value;\nEND_GROUP = foo\nEND;\n',
    )

  def testWriteTiffWithRPBAndIMDWithDisableReaddirOnOpen(self):
    """This represents upstream test: test_tiff_write_18_disable_readdir."""

    with gdaltest.config_option('GDAL_DISABLE_READDIR_ON_OPEN', 'TRUE'):
      self.testWriteTiffWithRPBAndIMD()

  def testWriteTiffWithRPCTXT(self):
    """This represents upstream test: test_tiff_write_rpc_txt."""

    inputpath = gcore_util.GetTestFilePath('rpc.vrt')
    tmpdir = self.create_tempdir().full_path
    txt_filename = os.path.join(tmpdir, 'tiff_write_rpc_txt_RPC.TXT')
    tmp_filename = os.path.join(tmpdir, 'tiff_write_rpc_txt.tif')
    rpb_filename = os.path.join(tmpdir, 'tiff_write_rpc_txt.RPB')
    ds_in = gdal.Open(inputpath)
    ds_in_without_imd = gdal.GetDriverByName('VRT').CreateCopy('', ds_in)
    ds_in_without_imd.SetMetadata(None, 'IMD')
    rpc_md = ds_in.GetMetadata('RPC')

    ds = self.driver.CreateCopy(
        tmp_filename,
        ds_in_without_imd,
        options=['PROFILE=BASELINE', 'RPCTXT=YES'],
    )

    self.assertIsNotNone(ds)
    self.assertEmpty(gdal.GetLastErrorMsg())
    ds_in = None
    ds = None
    gdal.Unlink(tmp_filename + '.aux.xml')
    self.assertFalse(os.path.exists(rpb_filename))
    self.assertTrue(os.path.exists(txt_filename))
    ds = gdal.Open(tmp_filename)
    self.CheckRPCsEqual(ds.GetMetadata('RPC'), rpc_md)
    ds = None
    self.driver.Delete(tmp_filename)
    self.assertFalse(os.path.exists(txt_filename))

  def testWritingTiffWithRPCInXml(self):
    """This represents upstream test: test_tiff_write_rpc_in_pam."""

    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'tiff_write_rpc_in_pam.tif')
    xml_filename = os.path.join(tmpdir, 'tiff_write_rpc_in_pam.tif.aux.xml')
    rpb_filename = os.path.join(tmpdir, 'tiff_write_rpc_in_pam.RPB')
    inputpath = gcore_util.GetTestFilePath('rpc.vrt')
    ds_in = gdal.Open(inputpath)
    rpc_md = ds_in.GetMetadata('RPC')

    ds = self.driver.CreateCopy(
        tmp_filename,
        ds_in,
        options=['PROFILE=BASELINE', 'RPB=NO'],
    )
    ds_in = None
    ds = None

    self.assertFalse(os.path.exists(xml_filename))
    self.assertFalse(os.path.exists(rpb_filename))
    ds = gdal.Open(tmp_filename)
    print(ds.GetMetadata('RPC'), rpc_md)
    # self.CheckRPCsEqual(ds.GetMetadata('RPC'), rpc_md)
    ds = None
    self.driver.Delete(tmp_filename)

  def testWriteOfPixelInterleavedImage(self):
    """This represents upstream test: test_tiff_write_19."""

    inputpath = gcore_util.GetTestFilePath('contig_strip.tif')
    src_ds = gdal.Open(inputpath)
    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'contig_strip_7.tif')

    new_ds = self.driver.CreateCopy(
        tmp_filename, src_ds, options=['NBITS=7', 'INTERLEAVE=PIXEL']
    )
    new_ds = None

    new_ds = gdal.Open(tmp_filename)
    self.assertEqual(
        new_ds.GetRasterBand(1).Checksum(), src_ds.GetRasterBand(1).Checksum()
    )
    self.assertEqual(
        new_ds.GetRasterBand(2).Checksum(), src_ds.GetRasterBand(2).Checksum()
    )
    self.assertEqual(
        new_ds.GetRasterBand(3).Checksum(), src_ds.GetRasterBand(3).Checksum()
    )
    new_ds = None
    src_ds = None

    self.driver.Delete(tmp_filename)

  def testWriteAndReadTiffTags(self):
    """This represents upstream test: test_tiff_write_20."""

    values = [
        ('TIFFTAG_DOCUMENTNAME', 'document_name'),
        ('TIFFTAG_IMAGEDESCRIPTION', 'image_description'),
        ('TIFFTAG_SOFTWARE', 'software'),
        ('TIFFTAG_DATETIME', '2009/01/01 13:01:08'),
        ('TIFFTAG_ARTIST', 'artitst'),
        ('TIFFTAG_HOSTCOMPUTER', 'host_computer'),
        ('TIFFTAG_COPYRIGHT', 'copyright'),
        ('TIFFTAG_XRESOLUTION', '100'),
        ('TIFFTAG_YRESOLUTION', '101'),
        ('TIFFTAG_RESOLUTIONUNIT', '2 (pixels/inch)'),
        ('TIFFTAG_MINSAMPLEVALUE', '1'),
        ('TIFFTAG_MAXSAMPLEVALUE', '2'),
    ]
    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'tags.tif')
    xml_filename = os.path.join(tmpdir, 'tags.tif.aux.xml')
    new_ds = self.driver.Create(tmp_filename, 1, 1, 1)
    new_ds.SetMetadata(dict(values))
    new_ds = None

    self.assertFalse(os.path.exists(xml_filename))

    with self.subTest('check metadata'):
      new_ds = gdal.Open(tmp_filename)
      md = new_ds.GetMetadata()
      for item in values:
        self.assertIn(item[0], md)
        self.assertEqual(md[item[0]], item[1])
      new_ds = None

    with self.subTest('check none property value'):
      ds = gdal.Open(tmp_filename, gdal.GA_Update)
      ds.SetMetadataItem('TIFFTAG_SOFTWARE', None)
      ds = None
      self.assertFalse(os.path.exists(xml_filename))
      ds = gdal.Open(tmp_filename)
      self.assertIsNone(ds.GetMetadataItem('TIFFTAG_SOFTWARE'))
      self.assertIsNotNone(ds.GetMetadataItem('TIFFTAG_DOCUMENTNAME'))
      ds = None

    with self.subTest('check empty metadata'):
      ds = gdal.Open(tmp_filename, gdal.GA_Update)
      ds.SetMetadata({})
      ds = None
      ds = gdal.Open(tmp_filename)
      got_md = ds.GetMetadata()
      ds = None
      self.assertEmpty(got_md)

    self.driver.Delete(tmp_filename)

  @parameterized.named_parameters(
      (
          'Test RGBA images with TIFFTAG_EXTRASAMPLES=EXTRASAMPLE_ASSOCALPHA',
          'stefan_full_rgba.tif',
          4,
          [],
      ),
      (
          'Test RGBA images with TIFFTAG_EXTRASAMPLES=EXTRASAMPLE_UNSPECIFIED',
          'stefan_full_rgba_photometric_rgb.tif',
          4,
          ['PHOTOMETRIC=RGB'],
      ),
      (
          'Test grey+alpha images with ALPHA=YES',
          'stefan_full_greyalpha.tif',
          2,
          ['ALPHA=YES'],
      ),
      (
          'Test grey+alpha images without ALPHA=YES',
          'stefan_full_greyalpha.tif',
          2,
          [],
      ),
  )
  def testCopyWithOptions(self, filename, raster_count, options):
    """This represents upstream tests: test_tiff_write_21, test_tiff_write_22, test_tiff_write_23, test_tiff_write_24."""

    input_path = gcore_util.GetTestFilePath(filename)
    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, filename)
    src_ds = gdal.Open(input_path)

    copied_ds = self.driver.CreateCopy(tmp_filename, src_ds, options=options)
    copied_ds = None
    self.CheckOpen(tmp_filename)

    self.assertEqual(self.src.RasterCount, raster_count)  # pyrefly: ignore[missing-attribute]
    self.CheckBandColorInterpretationsEqual(self.src, src_ds, raster_count)
    for i in range(raster_count):
      self.CheckBand(i + 1, src_ds.GetRasterBand(i + 1).Checksum())
    new_ds = None
    src_ds = None
    self.driver.Delete(tmp_filename)

  def testRGBAImageTiffInterfaceUsingCIELABImage(self):
    """This represents upstream test: test_tiff_write_25."""

    src_ds = gdal.Open(gcore_util.GetTestFilePath('cielab.tif'))

    self.assertEqual(src_ds.RasterCount, 4)
    self.assertEqual(src_ds.GetRasterBand(1).Checksum(), 6)
    self.assertEqual(src_ds.GetRasterBand(2).Checksum(), 3)
    self.assertEqual(src_ds.GetRasterBand(3).Checksum(), 0)
    self.assertEqual(src_ds.GetRasterBand(4).Checksum(), 3)
    self.assertEqual(
        src_ds.GetRasterBand(1).GetRasterColorInterpretation(), gdal.GCI_RedBand
    )
    self.assertEqual(
        src_ds.GetRasterBand(2).GetRasterColorInterpretation(),
        gdal.GCI_GreenBand,
    )
    self.assertEqual(
        src_ds.GetRasterBand(3).GetRasterColorInterpretation(),
        gdal.GCI_BlueBand,
    )
    self.assertEqual(
        src_ds.GetRasterBand(4).GetRasterColorInterpretation(),
        gdal.GCI_AlphaBand,
    )
    src_ds = None

  def testColorTableInTiff(self):
    """This represents upstream test: test_tiff_write_26."""

    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'ct8.tif')
    ds = self.driver.Create(tmp_filename, 1, 1, 1, gdal.GDT_Byte)
    color_table = gdal.ColorTable()
    color_table.SetColorEntry(0, (255, 255, 255, 255))
    color_table.SetColorEntry(1, (255, 255, 0, 255))
    color_table.SetColorEntry(2, (255, 0, 255, 255))
    color_table.SetColorEntry(3, (0, 255, 255, 255))
    ds.GetRasterBand(1).SetRasterColorTable(color_table)
    color_table = None
    ds = None

    ds = gdal.Open(tmp_filename)

    color_table = ds.GetRasterBand(1).GetRasterColorTable()
    self.assertEqual(color_table.GetCount(), 256)
    self.assertEqual(color_table.GetColorEntry(0), (255, 255, 255, 255))
    self.assertEqual(color_table.GetColorEntry(1), (255, 255, 0, 255))
    self.assertEqual(color_table.GetColorEntry(2), (255, 0, 255, 255))
    self.assertEqual(color_table.GetColorEntry(3), (0, 255, 255, 255))
    color_table = None
    ds = None
    self.driver.Delete(tmp_filename)

  def testColorTableIn16BitImageAfterCopy(self):
    """This represents upstream test: test_tiff_write_27."""

    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'ct16.tif')
    tmp_copy_filename = os.path.join(tmpdir, 'ct16_copy.tif')
    ds = self.driver.Create(tmp_filename, 1, 1, 1, gdal.GDT_UInt16)
    color_table = gdal.ColorTable()
    color_table.SetColorEntry(0, (255, 255, 255, 255))
    color_table.SetColorEntry(1, (255, 255, 0, 255))
    color_table.SetColorEntry(2, (255, 0, 255, 255))
    color_table.SetColorEntry(3, (0, 255, 255, 255))
    ds.GetRasterBand(1).SetRasterColorTable(color_table)
    color_table = None
    ds = None

    ds = gdal.Open(tmp_filename)
    new_ds = self.driver.CreateCopy(tmp_copy_filename, ds)
    new_ds = None
    ds = None
    ds = gdal.Open(tmp_copy_filename)

    color_table = ds.GetRasterBand(1).GetRasterColorTable()
    self.assertEqual(color_table.GetCount(), 65536)
    self.assertEqual(color_table.GetColorEntry(0), (255, 255, 255, 255))
    self.assertEqual(color_table.GetColorEntry(1), (255, 255, 0, 255))
    self.assertEqual(color_table.GetColorEntry(2), (255, 0, 255, 255))
    self.assertEqual(color_table.GetColorEntry(3), (0, 255, 255, 255))
    color_table = None
    ds = None
    self.driver.Delete(tmp_filename)
    self.driver.Delete(tmp_copy_filename)

  def testSetRasterColorInterpretationOn2ChannelImage(self):
    """This represents upstream test: test_tiff_write_28."""

    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'greyalpha.tif')
    ds = self.driver.Create(tmp_filename, 1, 1, 2)

    with self.subTest('Check initial RasterColorInterpretation'):
      self.assertEqual(
          ds.GetRasterBand(2).GetRasterColorInterpretation(), gdal.GCI_Undefined
      )

    with self.subTest('Check RasterColorInterpretation before writing to file'):
      ds.GetRasterBand(2).SetRasterColorInterpretation(gdal.GCI_AlphaBand)

      self.assertEqual(
          ds.GetRasterBand(2).GetRasterColorInterpretation(), gdal.GCI_AlphaBand
      )
      ds = None

    with self.subTest('Check RasterColorInterpretation after writing to file'):
      ds = gdal.Open(tmp_filename)

      self.assertEqual(
          ds.GetRasterBand(2).GetRasterColorInterpretation(), gdal.GCI_AlphaBand
      )
      ds = None
      self.driver.Delete(tmp_filename)

  def testSetRasterColorInterpretationOn4ChannelImage(self):
    """This represents upstream test: test_tiff_write_29."""

    with self.subTest(
        'Check if TIFFTAG_EXTRASAMPLES=EXTRASAMPLE_UNSPECIFIED applied'
    ):
      ds = self.driver.Create(
          '/vsimem/rgba.tif', 1, 1, 4, options=['PHOTOMETRIC=RGB']
      )

      self.assertEqual(
          ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0'
      )
      self.assertEqual(
          ds.GetRasterBand(4).GetRasterColorInterpretation(), gdal.GCI_Undefined
      )

    with self.subTest('Check if alpha is applied'):
      ds.GetRasterBand(4).SetRasterColorInterpretation(gdal.GCI_AlphaBand)

      self.assertEqual(
          ds.GetRasterBand(4).GetRasterColorInterpretation(), gdal.GCI_AlphaBand
      )
      self.assertEqual(
          ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '2'
      )
      ds = None
      self.assertIsNone(gdal.VSIStatL('/vsimem/rgba.tif.aux.xml'))

    with self.subTest('Check if RGBA file contains alpha'):
      ds = gdal.Open('/vsimem/rgba.tif')

      self.assertEqual(
          ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '2'
      )
      self.assertEqual(
          ds.GetRasterBand(4).GetRasterColorInterpretation(), gdal.GCI_AlphaBand
      )

    with self.subTest('Check if alpha is written to file'):
      ds = gdal.Open('/vsimem/rgba.tif')

      self.assertEqual(
          ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '2'
      )
      self.assertEqual(
          ds.GetRasterBand(4).GetRasterColorInterpretation(), gdal.GCI_AlphaBand
      )

    with self.subTest('Check if alpha can be cancelled'):
      self.driver.CreateCopy(
          '/vsimem/rgb_no_alpha.tif', ds, options=['ALPHA=NO']
      )
      ds = None
      self.assertIsNone(gdal.VSIStatL('/vsimem/rgb_no_alpha.tif.aux.xml'))

      ds = gdal.Open('/vsimem/rgb_no_alpha.tif')

      self.assertEqual(
          ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0'
      )
      self.assertEqual(
          ds.GetRasterBand(4).GetRasterColorInterpretation(), gdal.GCI_Undefined
      )

    with self.subTest('Check if alpha can be re-added'):
      self.driver.CreateCopy(
          '/vsimem/rgb_added_alpha.tif', ds, options=['ALPHA=YES']
      )
      ds = None
      self.assertIsNone(gdal.VSIStatL('/vsimem/rgb_added_alpha.tif.aux.xml'))

      ds = gdal.Open('/vsimem/rgb_added_alpha.tif')

      self.assertEqual(
          ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '2'
      )
      self.assertEqual(
          ds.GetRasterBand(4).GetRasterColorInterpretation(), gdal.GCI_AlphaBand
      )
      ds = None

    self.driver.Delete('/vsimem/rgba.tif')
    self.driver.Delete('/vsimem/rgb_no_alpha.tif')
    self.driver.Delete('/vsimem/rgb_added_alpha.tif')

  def testBigTIFFWithOption(self):
    """This represents upstream test: test_tiff_write_30."""

    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'bigtiff.tif')
    ds = self.driver.Create(tmp_filename, 1, 1, 1, options=['BigTIFF=YES'])
    ds = None

    with self.subTest('Check if BigTIFF is written to file'):
      ds = gdal.Open(tmp_filename)

      self.assertIsNotNone(ds)
      ds = None

    with self.subTest('Check if BigTIFF signature is correct'):
      fileobj = open(tmp_filename, mode='rb')
      binvalues = struct.unpack('B' * 4, fileobj.read(4))
      fileobj.close()
      self.driver.Delete(tmp_filename)

      self.assertIn(binvalues[2], [0, 0x2B])
      self.assertIn(binvalues[3], [0, 0x2B])

  def testBigTIFFImplicitlyMoreThan4GB(self):
    """This represents upstream test: test_tiff_write_31."""

    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'bigtiff.tif')
    ds = self.driver.Create(
        tmp_filename, 100000, 100000, 1, options=['SPARSE_OK=TRUE']
    )
    ds = None

    with self.subTest('Check if BigTIFF is written to file'):
      ds = gdal.Open(tmp_filename)

      self.assertIsNotNone(ds)
      ds = None

    with self.subTest('Check if BigTIFF signature is correct'):
      fileobj = open(tmp_filename, mode='rb')
      binvalues = struct.unpack('B' * 4, fileobj.read(4))
      fileobj.close()
      self.driver.Delete(tmp_filename)

      self.assertIn(binvalues[2], [0, 0x2B])
      self.assertIn(binvalues[3], [0, 0x2B])

  def testCreateRotatedImage(self):
    """This represents upstream test: test_tiff_write_32."""
    inputpath = gcore_util.GetTestFilePath('byte.vrt')
    ds_in = gdal.Open(inputpath)

    ds = self.driver.Create('/vsimem/byte_rotated.tif', 20, 20, gdal.GDT_Byte)
    gt = (10, 3.53553390593, 3.53553390593, 30, 3.53553390593, -3.53553390593)
    ds.SetGeoTransform(gt)
    data = ds_in.ReadRaster(0, 0, 20, 20)
    ds.WriteRaster(0, 0, 20, 20, data)
    ds_in = None
    new_ds = self.driver.CreateCopy('/vsimem/byte_rotated_copy.tif', ds)
    new_ds = None

    ds = gdal.Open('/vsimem/byte_rotated_copy.tif')
    new_gt = ds.GetGeoTransform()

    self.assertEqual(new_gt, gt)
    ds = None

  def testBigMetadata(self):
    """This represents upstream test: test_tiff_write_35."""

    tmpdir = self.create_tempdir().full_path
    tmpdir_filename = os.path.join(tmpdir, 'tw_35.tif')
    tmpdir_xml_filename = os.path.join(tmpdir, 'tw_35.tif.aux.xml')
    with self.subTest('Check if BigTIFF is written to file without xml'):
      big_string = 'a' * 12345678
      ds = self.driver.Create(tmpdir_filename, 1, 1, gdal.GDT_Byte)
      md = {}
      md['test'] = big_string

      ds.SetMetadata(md)

      ds = None
      self.assertFalse(os.path.exists(tmpdir_xml_filename))

    with self.subTest('Check metadata preserved'):
      ds = gdal.Open(tmpdir_filename)

      self.assertEqual(ds.GetMetadataItem('test'), big_string)
      ds = None
      self.driver.Delete(tmpdir_filename)

  @parameterized.named_parameters(
      (
          'Test copy with NBITS=9, INTERLEAVE=PIXEL',
          'uint16_3band.vrt',
          '9',
          'PIXEL',
      ),
      (
          'Test copy with NBITS=9, INTERLEAVE=BAND',
          'uint16_3band.vrt',
          '9',
          'BAND',
      ),
      (
          'Test copy with NBITS=12, INTERLEAVE=PIXEL',
          'uint16_3band.vrt',
          '12',
          'PIXEL',
      ),
      (
          'Test copy with NBITS=12, INTERLEAVE=BAND',
          'uint16_3band.vrt',
          '12',
          'BAND',
      ),
      (
          'Test copy with NBITS=17, INTERLEAVE=PIXEL',
          'uint32_3band.vrt',
          '17',
          'PIXEL',
      ),
      (
          'Test copy with NBITS=17, INTERLEAVE=BAND',
          'uint32_3band.vrt',
          '17',
          'BAND',
      ),
      (
          'Test copy with NBITS=24, INTERLEAVE=PIXEL',
          'uint32_3band.vrt',
          '24',
          'PIXEL',
      ),
      (
          'Test copy with NBITS=24, INTERLEAVE=BAND',
          'uint32_3band.vrt',
          '24',
          'BAND',
      ),
  )
  def testWriteBigOddBits(self, vrt_path, nbits, interleaving):
    """This represents upstream test: test_tiff_write_36, test_tiff_write_37, test_tiff_write_38, test_tiff_write_39, test_tiff_write_40, test_tiff_write_41, test_tiff_write_42, test_tiff_write_43."""

    vrtfilename = gcore_util.GetTestFilePath(vrt_path)
    tmpdir = self.create_tempdir().full_path
    tmpfilename = os.path.join(tmpdir, 'tmp.tif')
    ds_in = gdal.Open(vrtfilename)

    ds = self.driver.CreateCopy(
        tmpfilename,
        ds_in,
        options=[f'NBITS={nbits}', f'INTERLEAVE={interleaving}'],
    )
    ds_in = None
    ds = None
    ds = gdal.Open(tmpfilename)

    self.assertEqual(
        ds.GetRasterBand(1).GetMetadata('IMAGE_STRUCTURE')['NBITS'], nbits
    )
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
    self.assertEqual(ds.GetRasterBand(2).Checksum(), 4672)
    self.assertEqual(ds.GetRasterBand(3).Checksum(), 4672)
    self.assertEqual(
        ds.GetMetadata('IMAGE_STRUCTURE')['INTERLEAVE'], interleaving
    )
    ds = None
    self.driver.Delete(tmpfilename)

  @parameterized.named_parameters(
      (
          'Test create with NBITS=9',
          '/vsimem/tw_44.tif',
          '/vsimem/tw_44_copy.tif',
          gdal.GDT_UInt16,
          '9',
      ),
      (
          'Test create with NBITS=17',
          '/vsimem/tw_45.tif',
          '/vsimem/tw_45_copy.tif',
          gdal.GDT_UInt32,
          '17',
      ),
  )
  def testCreateWithNBITSAndPreservationThroughCreateCopy(
      self, vsimem_filename, vsimem_filename_copy, gdal_type, nbits
  ):
    """This represents upstream test: test_tiff_write_44, test_tiff_write_45."""

    with self.subTest('Check create'):
      ds = self.driver.Create(
          vsimem_filename, 1, 1, 1, gdal_type, options=[f'NBITS={nbits}']
      )
      ds = None

      ds = gdal.Open(vsimem_filename)
      bnd = ds.GetRasterBand(1)
      md = bnd.GetMetadata('IMAGE_STRUCTURE')
      bnd = None

      self.assertEqual(md['NBITS'], nbits)

    with self.subTest('Check copy'):
      ds2 = self.driver.CreateCopy(vsimem_filename_copy, ds)
      ds2 = None

      ds2 = gdal.Open(vsimem_filename_copy)
      bnd = ds2.GetRasterBand(1)
      md = bnd.GetMetadata('IMAGE_STRUCTURE')
      bnd = None

      self.assertEqual(md['NBITS'], nbits)
      ds2 = None

    ds = None
    self.driver.Delete(vsimem_filename)
    self.driver.Delete(vsimem_filename_copy)

  def testCorrectRoundTripOfReadWriteBlock(self):
    """This represents upstream test: test_tiff_write_46."""

    gdal.SetCacheMax(0)
    ds = self.driver.Create(
        '/vsimem/tiff_write_46_1.tif', 10, 10, 1, options=['NBITS=1']
    )
    ds.GetRasterBand(1).Fill(0)
    ds2 = self.driver.Create(
        '/vsimem/tiff_write_46_2.tif', 10, 10, 1, options=['NBITS=1']
    )
    ds2.GetRasterBand(1).Fill(1)
    ones = ds2.ReadRaster(0, 0, 10, 1)
    ds.ReadRaster(0, 0, 10, 1)
    ds.WriteRaster(0, 0, 10, 1, ones)

    ds3 = self.driver.Create('/vsimem/tiff_write_46_3.tif', 10, 10, 1)
    ds3.GetRasterBand(1).Fill(1)

    data = ds.ReadRaster(0, 0, 10, 1)
    self.assertEqual(
        struct.unpack('B' * 10, data), (1, 1, 1, 1, 1, 1, 1, 1, 1, 1)
    )
    ds = None
    ds2 = None
    ds3 = None
    self.driver.Delete('/vsimem/tiff_write_46_1.tif')
    self.driver.Delete('/vsimem/tiff_write_46_2.tif')
    self.driver.Delete('/vsimem/tiff_write_46_3.tif')

  def testCreateSimpleFileByCopyingExistingWithOptionsWithSetCacheMax(self):
    """This represents upstream test: test_tiff_write_47."""

    gdal.SetCacheMax(0)

    self.testCreateSimpleFileByCopyingExistingWithOptions()

  def testCreateSimpleFileByCopyingExistingWithOptionsWithnYOffNotAligned(self):
    """This represents upstream test: test_tiff_write_48."""

    gdal.SetCacheMax(0)
    tmpdir = self.create_tempdir().full_path
    tmp_filename = os.path.join(tmpdir, 'tiff_write_48.tif')
    src_ds = gdal.Open(gcore_util.GetTestFilePath('utmsmall.tif'))
    new_ds = gdal.GetDriverByName('GTiff').Create(
        tmp_filename,
        100,
        100,
        1,
        options=['TILED=YES', 'BLOCKXSIZE=96', 'BLOCKYSIZE=96'],
    )
    data = src_ds.ReadRaster(0, 0, 100, 1)
    data2 = src_ds.ReadRaster(0, 1, 100, 99)
    new_ds.WriteRaster(0, 1, 100, 99, data2)
    new_ds.WriteRaster(0, 0, 100, 1, data)

    new_ds = None
    new_ds = gdal.Open(tmp_filename)

    self.assertEqual(new_ds.GetRasterBand(1).Checksum(), 50054)
    new_ds = None

    self.driver.Delete(tmp_filename)

  def testCopyingCMYKTIFFToCMYKTIFF(self):
    """This represents upstream test: test_tiff_write_49."""

    src_ds = gdal.Open(
        f"GTIFF_RAW:{gcore_util.GetTestFilePath('rgbsmall_cmyk.tif')}"
    )

    with self.subTest('Check copy'):
      new_ds = gdal.GetDriverByName('GTiff').CreateCopy(
          '/vsimem/tiff_write_49.tif', src_ds, options=['PHOTOMETRIC=CMYK']
      )

      self.assertEqual(
          new_ds.GetRasterBand(1).GetRasterColorInterpretation(),
          gdal.GCI_CyanBand,
      )
      new_ds = None

    with self.subTest('Check open'):
      new_ds = gdal.Open('GTIFF_RAW:/vsimem/tiff_write_49.tif')

      for i in range(4):
        self.assertEqual(
            new_ds.GetRasterBand(i + 1).Checksum(),
            src_ds.GetRasterBand(i + 1).Checksum(),
        )
      src_ds = None
      new_ds = None
      self.driver.Delete('/vsimem/tiff_write_49.tif')

  def testCreatingCMYKTIFFFromCMYKTIFF(self):
    """This represents upstream test: test_tiff_write_50."""

    src_ds = gdal.Open(
        f"GTIFF_RAW:{gcore_util.GetTestFilePath('rgbsmall_cmyk.tif')}"
    )

    with self.subTest('Check create'):
      new_ds = gdal.GetDriverByName('GTiff').Create(
          '/vsimem/tiff_write_50.tif',
          src_ds.RasterXSize,
          src_ds.RasterYSize,
          4,
          options=['PHOTOMETRIC=CMYK'],
      )

      for i in range(4):
        data = src_ds.GetRasterBand(i + 1).ReadRaster(
            0, 0, src_ds.RasterXSize, src_ds.RasterYSize
        )
        new_ds.GetRasterBand(i + 1).WriteRaster(
            0, 0, src_ds.RasterXSize, src_ds.RasterYSize, data
        )

      self.assertEqual(
          new_ds.GetRasterBand(1).GetRasterColorInterpretation(),
          gdal.GCI_CyanBand,
      )
      new_ds = None

    with self.subTest('Check open'):
      new_ds = gdal.Open('GTIFF_RAW:/vsimem/tiff_write_50.tif')

      for i in range(4):
        self.assertEqual(
            new_ds.GetRasterBand(i + 1).Checksum(),
            src_ds.GetRasterBand(i + 1).Checksum(),
        )
      src_ds = None
      new_ds = None
      self.driver.Delete('/vsimem/tiff_write_50.tif')

  def testSetNoDataValueByte(self):
    filename = '/vsimem/setnodatavalue.tif'
    value = 123
    nodata = 255
    width = 2
    height = 1
    bands = 1
    data = np.array([[value, nodata]])

    dst = self.driver.Create(filename, width, height, bands, gdal.GDT_Byte)
    band = dst.GetRasterBand(1)
    band.WriteArray(data)
    band.SetNoDataValue(nodata)
    band = None
    dst = None

    src = gdal.Open(filename)
    band = src.GetRasterBand(1)
    data_result = band.ReadAsArray()
    self.assertEqual(nodata, band.GetNoDataValue())
    np.testing.assert_array_equal(data, data_result)
    band = None
    src = None

    self.driver.Delete(filename)

  def _tsan_safe_threads(self, requested: str | int) -> str:
    """Returns '1' under TSan to avoid FlushCacheInternal bit-field race."""
    # TODO: b/335317901 - Remove once upstream FlushCacheInternal race is
    # fixed. FlushCacheInternal clears m_bLoadedBlockDirty before
    # WaitCompletion, racing with worker threads in RestoreVolatileParameters
    # (gtiffdataset.h:256, gtiffdataset_write.cpp:2188; see
    # gtiffdataset_write_test.cc:1006).
    if os.environ.get('GDAL_TEST_TSAN') == '1':
      return '1'
    return str(requested)

  def _tsan_safe_options(
      self, options: list[str] | tuple[str, ...]
  ) -> list[str]:
    """Rewrites NUM_THREADS=* options to 1 when running under TSan."""
    return [
        (
            f'NUM_THREADS={self._tsan_safe_threads(opt.split("=", 1)[1])}'
            if opt.startswith('NUM_THREADS=')
            else opt
        )
        for opt in options
    ]

  # Upstream: test_tiff_write_tiled_blockxsize_not_tiled
  def test_tiled_blockxsize_warns_when_not_tiled(self) -> None:
    vsi_dir = self._vsimem_dir('tiled_blockxsize_not_tiled')
    with self._exceptions_enabled(), self._capture_errors() as errors:
      with self.driver.Create(
          f'{vsi_dir}/test.tif',
          32,
          32,
          1,
          gdal.GDT_Byte,
          ['BLOCKXSIZE=16', 'BLOCKYSIZE=16'],
      ):
        pass
    self.assertTrue(
        any(
            err_cls == gdal.CE_Warning
            and 'BLOCKXSIZE can only be used with TILED=YES' in msg
            for err_cls, _, msg in errors
        ),
        errors,
    )

  # Upstream: test_tiff_write_tiled_blocksize_invalid
  @parameterized.named_parameters(
      ('bad_blockxsize', 'BLOCKXSIZE', 12, 16),
      ('bad_blockysize', 'BLOCKYSIZE', 16, 12),
  )
  def test_tiled_blocksize_invalid_fails(
      self, expected_option: str, blockxsize: int, blockysize: int
  ) -> None:
    vsi_dir = self._vsimem_dir(f'tiled_blocksize_invalid_{expected_option}')
    out_path = f'{vsi_dir}/test.tif'
    with self._exceptions_enabled(), gdal.quiet_errors():
      with self.assertRaisesRegex(
          RuntimeError, f'{expected_option} must be a multiple of 16'
      ):
        self.driver.Create(
            out_path,
            32,
            32,
            1,
            gdal.GDT_Byte,
            [
                'TILED=YES',
                f'BLOCKXSIZE={blockxsize}',
                f'BLOCKYSIZE={blockysize}',
            ],
        )
    self.assertIsNone(gdal.VSIStatL(out_path))

  # Upstream: test_tiff_write_51
  def test_update_projection_clears_existing_geotags(self) -> None:
    vsi_dir = self._vsimem_dir('write_51')
    target_path = f'{vsi_dir}/utm_updated.tif'
    ref_path = f'{vsi_dir}/ref.tif'
    src_bytes = pathlib.Path(
        gcore_util.GetTestFilePath('utmsmall.tif')
    ).read_bytes()
    gdal.FileFromMemBuffer(target_path, src_bytes)

    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.SetFromUserInput('EPSG:32601')
      wkt_32601 = srs.ExportToWkt()
      with gdal.Open(target_path, gdal.GA_Update) as ds:
        ds.SetProjection(wkt_32601)
      with self.driver.Create(ref_path, 1, 1, 1) as ref_ds:
        ref_ds.SetProjection(wkt_32601)
      with gdal.Open(ref_path) as ref_ds:
        expected_wkt = ref_ds.GetProjection()
      with gdal.Open(target_path) as ds:
        wkt = ds.GetProjection()

    self.assertNotIn('NAD', wkt)
    self.assertNotIn('North Am', wkt)
    self.assertIn('WGS 84 / UTM zone 1N', wkt)
    self.assertEqual(wkt, expected_wkt)

  # Upstream: test_tiff_write_52
  def test_update_paletted_tiff_color_table(self) -> None:
    vsi_dir = self._vsimem_dir('write_52')
    path = f'{vsi_dir}/palette.tif'
    self._create_paletted_tiff(path)

    test_ct_data = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255, 0)]
    test_ct = gdal.ColorTable()
    for idx, entry in enumerate(test_ct_data):
      test_ct.SetColorEntry(idx, entry)

    with self._exceptions_enabled():
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).SetRasterColorTable(test_ct)
      with gdal.Open(path) as ds:
        ct = ds.GetRasterBand(1).GetRasterColorTable()
        self.assertIsNotNone(ct)
        self.assertEqual(ct.GetColorEntry(0), (255, 0, 0, 255))
        self.assertEqual(ct.GetColorEntry(1), (0, 255, 0, 255))
        self.assertEqual(ct.GetColorEntry(2), (0, 0, 255, 255))
        # TIFFTAG_COLORMAP only stores RGB (no alpha channel).
        self.assertEqual(ct.GetColorEntry(3), (255, 255, 255, 255))

  # Upstream: test_tiff_write_53, test_tiff_write_53_bis
  @parameterized.named_parameters(
      ('without_overview', False),
      ('with_overview', True),
  )
  def test_create_palette_then_set_color_table(
      self, build_overview: bool
  ) -> None:
    vsi_dir = self._vsimem_dir(f'write_53_ovr_{build_overview}')
    path = f'{vsi_dir}/palette.tif'
    test_ct_data = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255, 0)]
    test_ct = gdal.ColorTable()
    for idx, entry in enumerate(test_ct_data):
      test_ct.SetColorEntry(idx, entry)

    with self._exceptions_enabled():
      with self.driver.Create(
          path, 30, 50, 1, options=['PHOTOMETRIC=PALETTE']
      ) as ds:
        ds.GetRasterBand(1).Fill(10)
        if build_overview:
          ds.BuildOverviews('NONE', overviewlist=[2])
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).SetRasterColorTable(test_ct)
      with gdal.Open(path) as ds:
        ct = ds.GetRasterBand(1).GetRasterColorTable()
        self.assertIsNotNone(ct)
        self.assertEqual(ct.GetColorEntry(0), (255, 0, 0, 255))
        # TIFFTAG_COLORMAP only stores RGB (no alpha channel).
        self.assertEqual(ct.GetColorEntry(3), (255, 255, 255, 255))
        if build_overview:
          self.assertEqual(ds.GetRasterBand(1).GetOverviewCount(), 1)

  # Upstream: test_tiff_write_54
  def test_create_jpeg_ycbcr_tiled_write_without_reopen(self) -> None:
    vsi_dir = self._vsimem_dir('write_54')
    path = f'{vsi_dir}/ycbcr_jpeg.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          256,
          256,
          3,
          options=['TILED=YES', 'COMPRESS=JPEG', 'PHOTOMETRIC=YCBCR'],
      ) as ds:
        ds.GetRasterBand(1).Fill(255)
        ds.FlushCache()
      with gdal.Open(path) as ds:
        self.assertNotEqual(ds.GetRasterBand(1).Checksum(), 0)
        arr = ds.GetRasterBand(1).ReadAsArray()
        self.assertGreater(float(arr.mean()), 200.0)

  # Upstream: test_tiff_write_55
  def test_equirectangular_mars_projection_roundtrip(self) -> None:
    vsi_dir = self._vsimem_dir('write_55')
    path = f'{vsi_dir}/mars.tif'
    srs_expected = (
        'PROJCS["Equirectangular Mars",GEOGCS["GCS_Mars",DATUM["unknown",'
        'SPHEROID["unnamed",3394813.85797594,0]],PRIMEM["Greenwich",0],'
        'UNIT["degree",0.0174532925199433,AUTHORITY["EPSG","9122"]]],'
        'PROJECTION["Equirectangular"],PARAMETER["latitude_of_origin",-2],'
        'PARAMETER["central_meridian",184.412994384766],'
        'PARAMETER["standard_parallel_1",-15],PARAMETER["false_easting",0],'
        'PARAMETER["false_northing",0],UNIT["metre",1,'
        'AUTHORITY["EPSG","9001"]],AXIS["Easting",EAST],'
        'AXIS["Northing",NORTH]]'
    )
    with self._exceptions_enabled():
      with self.driver.Create(path, 256, 256, 1) as ds:
        ds.SetProjection(srs_expected)
        ds.SetGeoTransform((100, 1, 0, 200, 0, -1))
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetProjectionRef(), srs_expected)

  # Upstream: test_tiff_write_56
  def test_clear_colormap_from_paletted_tiff(self) -> None:
    vsi_dir = self._vsimem_dir('write_56')
    path = f'{vsi_dir}/palette.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 30, 50, 1, options=['PHOTOMETRIC=PALETTE']
      ) as ds:
        ds.GetRasterBand(1).Fill(10)
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).SetRasterColorTable(gdal.ColorTable())
      with gdal.Open(path) as ds:
        self.assertIsNone(ds.GetRasterBand(1).GetRasterColorTable())

  # Upstream: test_tiff_write_57
  def test_replace_north_up_geotransform_with_rotated(self) -> None:
    vsi_dir = self._vsimem_dir('write_57')
    path = f'{vsi_dir}/byte.tif'
    gdal.FileFromMemBuffer(
        path, pathlib.Path(gcore_util.GetTestFilePath('byte.tif')).read_bytes()
    )
    with self._exceptions_enabled():
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.SetGeoTransform([100, 1, 3, 200, 3, 1])
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetGeoTransform(), (100.0, 1.0, 3.0, 200.0, 3.0, 1.0)
        )

  # Upstream: test_tiff_write_58
  @parameterized.named_parameters(
      ('none', 'NONE'),
      ('jpeg', 'JPEG'),
      ('lzw', 'LZW'),
      ('deflate', 'DEFLATE'),
      ('packbits', 'PACKBITS'),
  )
  def test_partial_end_strips_compressions(self, compression: str) -> None:
    vsi_dir = self._vsimem_dir(f'write_58_{compression}')
    path = f'{vsi_dir}/strips.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 4, 4000, 1, options=[f'COMPRESS={compression}']
      ) as ds:
        ds.GetRasterBand(1).Fill(255)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 65241)
        np.testing.assert_array_equal(ds.GetRasterBand(1).ReadAsArray(), 255)

  # Upstream: test_tiff_write_59
  def test_nbits_partial_row_update(self) -> None:
    vsi_dir = self._vsimem_dir('write_59')
    for nbands in (1, 2):
      for nbits in (1, 8, 9, 12, 16, 17, 24, 32):
        with self.subTest(nbands=nbands, nbits=nbits):
          path = f'{vsi_dir}/b{nbands}_n{nbits}.tif'
          if nbits <= 8:
            gdal_type, ctype = gdal.GDT_Byte, 'B'
          elif nbits <= 16:
            gdal_type, ctype = gdal.GDT_UInt16, 'H'
          else:
            gdal_type, ctype = gdal.GDT_UInt32, 'I'
          with self._exceptions_enabled():
            with self.driver.Create(
                path, 10, 10, nbands, gdal_type, options=[f'NBITS={nbits}']
            ) as ds:
              ds.GetRasterBand(1).Fill(1)
            zeros = struct.pack(ctype * 10, *([0] * 10))
            with gdal.Open(path, gdal.GA_Update) as ds:
              ds.GetRasterBand(1).WriteRaster(0, 0, 10, 1, zeros)
            with gdal.Open(path) as ds:
              row0 = struct.unpack(
                  ctype * 10, ds.GetRasterBand(1).ReadRaster(0, 0, 10, 1)
              )
              row1 = struct.unpack(
                  ctype * 10, ds.GetRasterBand(1).ReadRaster(0, 1, 10, 1)
              )
              self.assertEqual(row0, (0,) * 10)
              self.assertEqual(row1, (1,) * 10)

  # Upstream: test_tiff_write_60
  @parameterized.named_parameters(
      ('tfw', 'TFW=YES', '.tfw'),
      ('worldfile', 'WORLDFILE=YES', '.wld'),
  )
  def test_baseline_profile_worldfile_sidecar(
      self, option: str, ext: str
  ) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    out_path = str(tmpdir / 'tiff_write_60.tif')
    sidecar_path = tmpdir / f'tiff_write_60{ext}'
    gt = (0.0, 1.0, 0.0, 50.0, 0.0, -1.0)

    with self._exceptions_enabled():
      with gdal.quiet_errors():
        with self.driver.Create(
            out_path, 10, 10, options=[option, 'PROFILE=BASELINE']
        ) as ds:
          ds.SetGeoTransform(gt)
      with gdal.quiet_errors(), gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetGeoTransform(), gt)
      self.driver.Delete(out_path)
      self.assertFalse(sidecar_path.exists())

      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        with gdal.quiet_errors():
          with self.driver.CreateCopy(
              out_path, src_ds, options=[option, 'PROFILE=BASELINE']
          ) as ds:
            ds.SetGeoTransform(gt)
      self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetGeoTransform(), gt)
      self.driver.Delete(out_path)
      self.assertFalse(sidecar_path.exists())

  # Upstream: test_tiff_write_61, test_tiff_write_62, test_tiff_write_63
  def test_bigtiff_creation_modes(self) -> None:
    vsi_dir = self._vsimem_dir('bigtiff_modes')
    with self._exceptions_enabled():
      if_needed_path = f'{vsi_dir}/if_needed.tif'
      with self.driver.Create(
          if_needed_path,
          50000,
          50000,
          1,
          options=['BIGTIFF=IF_NEEDED', 'SPARSE_OK=TRUE'],
      ):
        pass
      with gdal.Open(if_needed_path):
        pass
      header = gcore_util.vsi_read_file_as_bytes(if_needed_path, 4)
      self.assertEqual(struct.unpack('<H', header[2:4])[0], 0x2A)

      if_safer_path = f'{vsi_dir}/if_safer.tif'
      with self.driver.Create(
          if_safer_path,
          50000,
          50000,
          1,
          options=['BIGTIFF=IF_SAFER', 'SPARSE_OK=TRUE'],
      ):
        pass
      with gdal.Open(if_safer_path):
        pass
      header = gcore_util.vsi_read_file_as_bytes(if_safer_path, 4)
      self.assertEqual(struct.unpack('<H', header[2:4])[0], 0x2B)

      with gdal.quiet_errors():
        with self.assertRaisesRegex(RuntimeError, 'BigTIFF'):
          self.driver.Create(
              f'{vsi_dir}/too_big.tif',
              150000,
              150000,
              1,
              options=['BIGTIFF=NO'],
          )

  # Upstream: test_tiff_write_64
  def test_wgs84_spatial_ref_preserved(self) -> None:
    vsi_dir = self._vsimem_dir('write_64')
    path = f'{vsi_dir}/wgs84.tif'
    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.SetFromUserInput('WGS84')
      srs.SetAxisMappingStrategy(osr.OAMS_TRADITIONAL_GIS_ORDER)
      with self.driver.Create(path, 1, 1, 1) as ds:
        ds.SetSpatialRef(srs)
      with gdal.Open(path) as ds:
        got_srs = ds.GetSpatialRef()
        self.assertIsNotNone(got_srs)
        self.assertIsSame(got_srs, srs)
        self.assertEqual(got_srs.GetAuthorityCode(None), '4326')
        self.assertEqual(got_srs.GetDataAxisToSRSAxisMapping(), [2, 1])

  # Upstream: test_tiff_write_xml, test_tiff_write_json
  @parameterized.named_parameters(
      ('xml', 'xml:test', '<doc><test xml:attr="abc"/></doc>'),
      ('json', 'json:test', '{"key":"value}'),
  )
  def test_write_xml_and_json_metadata(self, domain: str, doc: str) -> None:
    vsi_dir = self._vsimem_dir(f'md_{domain.replace(":", "_")}')
    path = f'{vsi_dir}/md.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 10, 10) as ds:
        ds.SetMetadata([doc], domain)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetMetadata(domain), [doc])

  # Upstream: test_tiff_write_66, test_tiff_write_67
  @parameterized.named_parameters(
      ('band_interleave', 'BAND'),
      ('pixel_interleave', 'PIXEL'),
  )
  def test_max_bands_65535(self, interleave: str) -> None:
    vsi_dir = self._vsimem_dir(f'max_bands_{interleave}')
    path = f'{vsi_dir}/bands65535.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 1, 1, 65535, options=[f'INTERLEAVE={interleave}']
      ):
        pass
      with gdal.Open(path) as ds:
        self.assertEqual(ds.RasterCount, 65535)
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 0)
        self.assertEqual(ds.GetRasterBand(65535).Checksum(), 0)
        self.assertEqual(ds.GetRasterBand(65535).ReadAsArray().tolist(), [[0]])

  # Upstream: test_tiff_write_68
  def test_set_color_table_on_lzw_create(self) -> None:
    vsi_dir = self._vsimem_dir('write_68')
    path = f'{vsi_dir}/lzw_ct.tif'
    with self._exceptions_enabled():
      ct = gdal.ColorTable()
      ct.SetColorEntry(0, (255, 255, 255, 255))
      ct.SetColorEntry(1, (255, 255, 0, 255))
      ct.SetColorEntry(2, (255, 0, 255, 255))
      ct.SetColorEntry(3, (0, 255, 255, 255))
      with self.driver.Create(path, 151, 161, options=['COMPRESS=LZW']) as ds:
        ds.GetRasterBand(1).SetRasterColorTable(ct)
        ds.GetRasterBand(1).Fill(255)
      with gdal.Open(path) as ds:
        band = ds.GetRasterBand(1)
        self.assertNotEqual(band.Checksum(), 0)
        np.testing.assert_array_equal(band.ReadAsArray(), 255)
        self.assertEqual(
            band.GetRasterColorTable().GetColorEntry(1), (255, 255, 0, 255)
        )

  # Upstream: test_tiff_write_69
  def test_sparse_ok_null_block_without_nodata(self) -> None:
    vsi_dir = self._vsimem_dir('write_69')
    path = f'{vsi_dir}/sparse.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 32, 32, 1, gdal.GDT_Int16, options=['SPARSE_OK=YES']
      ):
        pass
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 0)
        np.testing.assert_array_equal(ds.GetRasterBand(1).ReadAsArray(), 0)

  # Upstream: test_tiff_write_70
  def test_sparse_ok_null_block_with_nodata_and_delete(self) -> None:
    vsi_dir = self._vsimem_dir('write_70')
    ref_path = f'{vsi_dir}/ref.tif'
    path = f'{vsi_dir}/sparse.tif'
    with self._exceptions_enabled():
      with self.driver.Create(ref_path, 32, 32, 1, gdal.GDT_Int16) as ref_ds:
        ref_ds.GetRasterBand(1).Fill(-32768)
      with gdal.Open(ref_path) as ref_ds:
        expected_cs = ref_ds.GetRasterBand(1).Checksum()

      with self.driver.Create(
          path, 32, 32, 1, gdal.GDT_Int16, options=['SPARSE_OK=YES']
      ) as ds:
        ds.GetRasterBand(1).SetNoDataValue(0)
        self.assertLessEqual(gdal.VSIStatL(path).size, 8)
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).SetNoDataValue(-32768)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)
        np.testing.assert_array_equal(ds.GetRasterBand(1).ReadAsArray(), -32768)
      with gdal.Open(path, gdal.GA_Update) as ds:
        self.assertEqual(ds.GetRasterBand(1).DeleteNoDataValue(), 0)
        self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())
      self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())

  # Upstream: test_tiff_write_71
  def test_read_sparse_10gb_bigtiff(self) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    self._require_sparse_files(tmpdir)
    out_path = tmpdir / 'sparse_10gb.tif'
    header = pathlib.Path(
        gcore_util.GetTestFilePath('bigtiff_header_extract.tif')
    ).read_bytes()
    with open(out_path, 'wb') as f:
      f.write(header)
      f.write(b'\xa0\x86\x01\x00\x00\x00\x00\x00' * 100000)
      offsets = bytearray()
      offset = 1600252
      for _ in range(100000):
        offsets.extend(struct.pack('<Q', offset))
        offset += 100000
      f.write(offsets)
      f.seek(10001600252 - 1, 0)
      f.write(b'\x78')

    with self._exceptions_enabled(), gdal.Open(str(out_path)) as ds:
      data = ds.GetRasterBand(1).ReadRaster(99999, 99999, 1, 1)
      self.assertEqual(struct.unpack('b', data)[0], 0x78)

  # Upstream: test_tiff_write_72
  @parameterized.named_parameters(
      ('gdalgeotiff', 'GDALGeotiff'),
      ('geotiff', 'GEOTIFF'),
      ('baseline', 'BASELINE'),
  )
  def test_createcopy_ifd_at_offset_8(self, profile: str) -> None:
    vsi_dir = self._vsimem_dir(f'write_72_{profile}')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/out.tif'
    gdal.FileFromMemBuffer(
        src_path,
        pathlib.Path(gcore_util.GetTestFilePath('byte.tif')).read_bytes(),
    )
    with self._exceptions_enabled():
      with gdal.Open(src_path, gdal.GA_Update) as ds:
        ds.SetMetadata({'TEST_KEY': 'TestValue'})
      with gdal.Open(src_path) as src_ds:
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=['ENDIANNESS=LITTLE', f'PROFILE={profile}'],
        ):
          pass
      header = gcore_util.vsi_read_file_as_bytes(out_path, 8)
      self.assertEqual(struct.unpack('<I', header[4:8])[0], 8)

  # Upstream: test_tiff_write_73
  def test_create_ifd_remains_at_offset_8_after_update(self) -> None:
    vsi_dir = self._vsimem_dir('write_73')
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.SetFromUserInput('EPSG:32601')
      with self.driver.Create(
          out_path, 10, 10, options=['ENDIANNESS=LITTLE']
      ) as ds:
        ds.SetGeoTransform([1, 0.01, 0, 1, 0, -0.01])
        ds.SetProjection(srs.ExportToWkt())
        ds.SetMetadata({'TEST_KEY': 'TestValue'})
        ds.BuildOverviews('NONE', [2])
        ds.GetRasterBand(1).Fill(255)
      header = gcore_util.vsi_read_file_as_bytes(out_path, 8)
      self.assertEqual(struct.unpack('<I', header[4:8])[0], 8)

      with gdal.Open(out_path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).Fill(0)
      header = gcore_util.vsi_read_file_as_bytes(out_path, 8)
      self.assertEqual(struct.unpack('<I', header[4:8])[0], 8)

  # Upstream: test_tiff_write_74
  def test_12bit_jpeg_support(self) -> None:
    # Google3 builds 8-bit libjpeg-turbo without JPEG_DUAL_MODE_8_12
    # (tif_config.h:99,102), so reading 12-bit JPEG data rejects precision 12.
    src_path = gcore_util.GetTestFilePath('mandrilmini_12bitjpeg.tif')
    with (
        self._exceptions_enabled(),
        gdal.Open(src_path) as ds,
        gdal.quiet_errors(),
    ):
      with self.assertRaisesRegex(
          RuntimeError,
          r'Improper JPEG data precision|Unsupported JPEG data precision 12',
      ):
        ds.GetRasterBand(1).ReadRaster(0, 0, 1, 1)

  # Upstream: test_tiff_write_75
  def test_flush_cache_alone_does_not_crash(self) -> None:
    vsi_dir = self._vsimem_dir('write_75')
    path = f'{vsi_dir}/empty.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1, 1) as ds:
        ds.FlushCache()
      with gdal.Open(path) as ds:
        self.assertEqual(ds.RasterXSize, 1)
        self.assertEqual(ds.GetRasterBand(1).ReadAsArray().tolist(), [[0]])

  # Upstream: test_tiff_write_76
  def test_ccittfax4_all_in_one_strip(self) -> None:
    vsi_dir = self._vsimem_dir('write_76')
    out_path = f'{vsi_dir}/g4.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('slim_g4.tif')) as src_ds:
        compression = src_ds.GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE')
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                f'BLOCKYSIZE={src_ds.RasterYSize}',
                f'COMPRESS={compression}',
            ],
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 3322)

  # Upstream: test_tiff_write_77
  @parameterized.named_parameters(
      ('pixel', 'PIXEL'),
      ('band', 'BAND'),
  )
  def test_all_in_one_strip_lzw_multiband(self, interleaving: str) -> None:
    vsi_dir = self._vsimem_dir(f'write_77_{interleaving}')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 1, 5000, 3) as src_ds:
        src_ds.GetRasterBand(2).Fill(255)
      with gdal.Open(src_path) as src_ds:
        expected_cs = [src_ds.GetRasterBand(i + 1).Checksum() for i in range(3)]

        def verify_band_reads(ds: gdal.Dataset) -> None:
          for band_idx, line_idx in (
              (1, 0),
              (1, 5),
              (1, 3),
              (2, 10),
              (1, 100),
              (2, 1000),
              (2, 500),
              (1, 500),
              (2, 500),
              (2, 4999),
              (3, 4999),
              (1, 4999),
          ):
            cs = ds.GetRasterBand(band_idx).Checksum(0, line_idx, 1, 1)
            self.assertEqual(cs, 255 % 7 if band_idx == 2 else 0)
          for i in range(3):
            self.assertEqual(ds.GetRasterBand(i + 1).Checksum(), expected_cs[i])

        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                f'BLOCKYSIZE={src_ds.RasterYSize}',
                'COMPRESS=LZW',
                f'INTERLEAVE={interleaving}',
            ],
        ) as ds:
          verify_band_reads(ds)
        with gdal.Open(out_path) as ds:
          verify_band_reads(ds)

  # Upstream: test_tiff_write_78
  def test_all_in_one_strip_ycbcr_jpeg(self) -> None:
    vsi_dir = self._vsimem_dir('write_78')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 16, 2048, 3) as src_ds:
        src_ds.GetRasterBand(2).Fill(255)
      with gdal.Open(src_path) as src_ds:
        expected_cs = [src_ds.GetRasterBand(i + 1).Checksum() for i in range(3)]
        expected_cs[2] = 32768
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                f'BLOCKYSIZE={src_ds.RasterYSize}',
                'COMPRESS=JPEG',
                'PHOTOMETRIC=YCBCR',
            ],
        ) as new_ds:
          new_ds.FlushCache()
          self.assertEqual(new_ds.GetRasterBand(1).GetBlockSize(), [16, 1])
          for band_idx, line_idx in (
              (1, 0),
              (1, 5),
              (1, 3),
              (2, 10),
              (1, 100),
              (2, 1000),
              (2, 500),
              (1, 500),
              (2, 2047),
              (3, 2047),
              (1, 2047),
          ):
            cs = new_ds.GetRasterBand(band_idx).Checksum(0, line_idx, 1, 1)
            expected = {1: 0, 2: 255 % 7, 3: 1}[band_idx]
            self.assertEqual(cs, expected)
          for i in range(3):
            self.assertEqual(
                new_ds.GetRasterBand(i + 1).Checksum(), expected_cs[i]
            )

  # Upstream: test_tiff_write_79
  def test_area_or_point_metadata_update(self) -> None:
    vsi_dir = self._vsimem_dir('write_79')
    path = f'{vsi_dir}/area_or_point.tif'
    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.SetFromUserInput('EPSG:32601')
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetProjection(srs.ExportToWkt())

      for do_proj in (False, True):
        for check_just_after in (False, True):
          with gdal.Open(path) as ds:
            if do_proj:
              ds.GetProjectionRef()
            self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Area')

          with gdal.Open(path, gdal.GA_Update) as ds:
            if do_proj:
              ds.GetProjectionRef()
            ds.SetMetadataItem('AREA_OR_POINT', 'Point')
            if check_just_after:
              self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')
          self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))

          with gdal.Open(path) as ds:
            if do_proj:
              ds.GetProjectionRef()
            self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

          with gdal.Open(path, gdal.GA_Update) as ds:
            if do_proj:
              ds.GetProjectionRef()
            ds.SetMetadata({'AREA_OR_POINT': 'Area'})
            if check_just_after:
              self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Area')

          with gdal.Open(path) as ds:
            if do_proj:
              ds.GetProjectionRef()
            self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Area')

  # Upstream: test_tiff_write_80
  def test_scale_and_offset_internal_and_pam(self) -> None:
    vsi_dir = self._vsimem_dir('write_80')
    path = f'{vsi_dir}/scale_offset.tif'
    copy_path = f'{vsi_dir}/copy.tif'
    ro_path = f'{vsi_dir}/ro.tif'

    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1) as ds:
        ds.GetRasterBand(1).SetScale(100)
        ds.GetRasterBand(1).SetOffset(1000)
      self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))

      with gdal.Open(path) as src_ds:
        self.assertEqual(src_ds.GetRasterBand(1).GetScale(), 100)
        self.assertEqual(src_ds.GetRasterBand(1).GetOffset(), 1000)
        with self.driver.CreateCopy(copy_path, src_ds):
          pass
      with gdal.Open(copy_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetScale(), 100)
        self.assertEqual(ds.GetRasterBand(1).GetOffset(), 1000)

      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).SetScale(1)
        ds.GetRasterBand(1).SetOffset(0)
      with gdal.Open(path) as ds:
        self.assertIsNone(ds.GetRasterBand(1).GetScale())
        self.assertIsNone(ds.GetRasterBand(1).GetOffset())

      # Default GDAL_PAM_ENABLED=NO in Google3: read-only updates do not emit
      # .aux.xml or persist.
      with self.driver.Create(ro_path, 1, 1) as ds:
        self.assertIsNone(ds.GetRasterBand(1).GetScale())
        self.assertIsNone(ds.GetRasterBand(1).GetOffset())
      with gdal.Open(ro_path) as ds:
        ds.GetRasterBand(1).SetScale(-100)
        ds.GetRasterBand(1).SetOffset(-1000)
      self.assertIsNone(gdal.VSIStatL(f'{ro_path}.aux.xml'))
      with gdal.Open(ro_path) as ds:
        self.assertIsNone(ds.GetRasterBand(1).GetScale())
        self.assertIsNone(ds.GetRasterBand(1).GetOffset())

      # Upstream PAM behavior when GDAL_PAM_ENABLED=YES.
      with gdal.config_option('GDAL_PAM_ENABLED', 'YES'):
        with gdal.Open(ro_path) as ds:
          ds.GetRasterBand(1).SetScale(-100)
          ds.GetRasterBand(1).SetOffset(-1000)
        self.assertIsNotNone(gdal.VSIStatL(f'{ro_path}.aux.xml'))
        with gdal.Open(ro_path) as ds:
          self.assertEqual(ds.GetRasterBand(1).GetScale(), -100)
          self.assertEqual(ds.GetRasterBand(1).GetOffset(), -1000)
        with gdal.Open(ro_path) as ds:
          ds.GetRasterBand(1).SetScale(1)
          ds.GetRasterBand(1).SetOffset(0)
        self.assertIsNone(gdal.VSIStatL(f'{ro_path}.aux.xml'))
        with gdal.Open(ro_path) as ds:
          self.assertIsNone(ds.GetRasterBand(1).GetScale())
          self.assertIsNone(ds.GetRasterBand(1).GetOffset())

  # Upstream: test_tiff_write_81
  def test_gcp_in_aux_xml_respects_pam_setting(self) -> None:
    vsi_dir = self._vsimem_dir('write_81')
    tif_path = f'{vsi_dir}/byte.tif'
    gdal.FileFromMemBuffer(
        tif_path,
        pathlib.Path(gcore_util.GetTestFilePath('byte.tif')).read_bytes(),
    )
    aux_xml = (
        '<PAMDataset>'
        '  <GCPList Projection="EPSG:26711">'
        '    <GCP Id="" Pixel="0" Line="0" X="440720" Y="3751320"/>'
        '    <GCP Id="" Pixel="100" Line="0" X="446720" Y="3751320"/>'
        '    <GCP Id="" Pixel="0" Line="100" X="440720" Y="3745320"/>'
        '    <GCP Id="" Pixel="100" Line="100" X="446720" Y="3745320"/>'
        '  </GCPList>'
        '</PAMDataset>'
    )
    gdal.FileFromMemBuffer(f'{tif_path}.aux.xml', aux_xml.encode('ascii'))

    with self._exceptions_enabled():
      with gdal.Open(tif_path) as ds:
        self.assertEqual(ds.GetGCPCount(), 0)
        self.assertEqual(ds.GetGCPProjection(), '')
      with (
          gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
          gdal.Open(tif_path) as ds,
      ):
        self.assertEqual(ds.GetGCPCount(), 4)
        self.assertIn('26711', ds.GetGCPProjection())

  # Upstream: test_tiff_write_82
  def test_signedbyte_creation_option_writes_int8(self) -> None:
    vsi_dir = self._vsimem_dir('write_82')
    out_path = f'{vsi_dir}/signedbyte.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        with gdal.quiet_errors():
          with self.driver.CreateCopy(
              out_path, src_ds, options=['PIXELTYPE=SIGNEDBYTE']
          ):
            pass
      with gdal.Open(out_path) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(band.DataType, gdal.GDT_Int8)
        self.assertEqual(band.ComputeRasterMinMax(), (-124.0, 123.0))

  # Upstream: test_tiff_write_83
  def test_indexed_geotiff_with_extra_alpha_band(self) -> None:
    vsi_dir = self._vsimem_dir('write_83')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      ct = gdal.ColorTable()
      ct.SetColorEntry(127, (255, 255, 255, 255))
      with self.driver.Create(src_path, 1, 1, 2) as ds:
        ds.GetRasterBand(1).SetRasterColorTable(ct)
        ds.GetRasterBand(1).Fill(127)
        ds.GetRasterBand(2).Fill(255)
      with gdal.Open(src_path) as src_ds:
        with self.driver.CreateCopy(out_path, src_ds):
          pass
      with gdal.Open(out_path) as ds:
        ct2 = ds.GetRasterBand(1).GetRasterColorTable()
        self.assertIsNotNone(ct2)
        self.assertEqual(ct2.GetColorEntry(127), (255, 255, 255, 255))
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 127 % 7)
        self.assertEqual(ds.GetRasterBand(2).Checksum(), 255 % 7)
        self.assertEqual(ds.GetRasterBand(1).ReadAsArray().tolist(), [[127]])
        self.assertEqual(ds.GetRasterBand(2).ReadAsArray().tolist(), [[255]])

  # Upstream: test_tiff_write_84
  def test_jpeg_overview_quality_with_zero_cache(self) -> None:
    vsi_dir = self._vsimem_dir('write_84')
    path = f'{vsi_dir}/ovr_cache0.tif'
    prev_cache = gdal.GetCacheMax()
    try:
      gdal.SetCacheMax(0)
      with self._exceptions_enabled():
        with self.driver.Create(path, 128, 128, 3):
          pass
        with (
            gdal.Open(path) as ds,
            gdal.config_options(
                {'COMPRESS_OVERVIEW': 'JPEG', 'JPEG_QUALITY_OVERVIEW': '90'}
            ),
        ):
          ds.BuildOverviews('NEAREST', overviewlist=[2])
          ovr = ds.GetRasterBand(2).GetOverview(0)
          self.assertEqual(ovr.Checksum(), 0)
          np.testing.assert_array_equal(ovr.ReadAsArray(), 0)
    finally:
      gdal.SetCacheMax(prev_cache)

  # Upstream: test_tiff_write_85
  def test_unit_type_internal_and_pam(self) -> None:
    vsi_dir = self._vsimem_dir('write_85')
    path = f'{vsi_dir}/unittype.tif'
    copy_path = f'{vsi_dir}/copy.tif'
    ro_path = f'{vsi_dir}/ro.tif'

    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1) as ds:
        ds.GetRasterBand(1).SetUnitType('ft')
      self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as src_ds:
        self.assertEqual(src_ds.GetRasterBand(1).GetUnitType(), 'ft')
        with self.driver.CreateCopy(copy_path, src_ds):
          pass
      with gdal.Open(copy_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetUnitType(), 'ft')

      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).SetUnitType(None)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetUnitType(), '')

      with self.driver.Create(ro_path, 1, 1) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetUnitType(), '')
      with gdal.Open(ro_path) as ds:
        ds.GetRasterBand(1).SetUnitType('ft')
      self.assertIsNone(gdal.VSIStatL(f'{ro_path}.aux.xml'))
      with gdal.Open(ro_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetUnitType(), '')

      with gdal.config_option('GDAL_PAM_ENABLED', 'YES'):
        with gdal.Open(ro_path) as ds:
          ds.GetRasterBand(1).SetUnitType('ft')
        self.assertIsNotNone(gdal.VSIStatL(f'{ro_path}.aux.xml'))
        with gdal.Open(ro_path) as ds:
          self.assertEqual(ds.GetRasterBand(1).GetUnitType(), 'ft')
        with gdal.Open(ro_path) as ds:
          ds.GetRasterBand(1).SetUnitType(None)
        self.assertIsNone(gdal.VSIStatL(f'{ro_path}.aux.xml'))
        with gdal.Open(ro_path) as ds:
          self.assertEqual(ds.GetRasterBand(1).GetUnitType(), '')

  # Upstream: test_tiff_write_86
  def test_esri_xml_metadata_with_esri_xml_pam(self) -> None:
    vsi_dir = self._vsimem_dir('write_86')
    path = f'{vsi_dir}/esri.tif'
    copy_path = f'{vsi_dir}/esri_copy.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_options({'ESRI_XML_PAM': 'YES', 'GDAL_PAM_ENABLED': 'YES'}),
    ):
      with self.driver.Create(path, 100, 100, 1, gdal.GDT_Byte) as ds:
        ds.SetMetadata(['<abc></abc>'], 'xml:ESRI')
        ds.SetMetadataItem('BaseTest', 'Value')
      self.assertIsNotNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetMetadata('xml:ESRI'), ['<abc />\n'])
        self.assertEqual(ds.GetMetadataItem('BaseTest'), 'Value')

      gdal.Rename(f'{path}.aux.xml', f'{path}.aux.xml.hidden')
      with gdal.Open(path) as ds:
        self.assertIsNone(ds.GetMetadata('xml:ESRI'))
        self.assertEqual(ds.GetMetadataItem('BaseTest'), 'Value')

      gdal.Rename(f'{path}.aux.xml.hidden', f'{path}.aux.xml')
      with gdal.Open(path) as src_ds:
        with self.driver.CreateCopy(copy_path, src_ds):
          pass
      self.assertIsNotNone(gdal.VSIStatL(f'{copy_path}.aux.xml'))
      with gdal.Open(copy_path) as ds:
        self.assertEqual(ds.GetMetadata('xml:ESRI'), ['<abc />\n'])
        self.assertEqual(ds.GetMetadataItem('BaseTest'), 'Value')
      gdal.Unlink(f'{copy_path}.aux.xml')
      with gdal.Open(copy_path) as ds:
        self.assertIsNone(ds.GetMetadata('xml:ESRI'))
        self.assertEqual(ds.GetMetadataItem('BaseTest'), 'Value')

  # Upstream: test_tiff_write_87
  def test_copy_src_overviews_cog_layout_and_offsets(self) -> None:
    vsi_dir = self._vsimem_dir('write_87')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with gdal.Translate(
          src_path,
          gcore_util.GetTestFilePath('utmsmall.tif'),
          options='-a_nodata 0',
      ):
        pass
      with gdal.Open(src_path, gdal.GA_Update) as src_ds:
        src_ds.BuildOverviews('NEAR', overviewlist=[2, 4])
        expected_cs1 = src_ds.GetRasterBand(1).GetOverview(0).Checksum()
        expected_cs2 = src_ds.GetRasterBand(1).GetOverview(1).Checksum()
        with self.driver.CreateCopy(
            dst_path,
            src_ds,
            options=['COPY_SRC_OVERVIEWS=YES', 'ENDIANNESS=LITTLE'],
        ):
          pass

      with gdal.Open(dst_path) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(band.GetOverview(0).Checksum(), expected_cs1)
        self.assertEqual(band.GetOverview(1).Checksum(), expected_cs2)
        self.assertEqual(band.GetOverview(0).GetNoDataValue(), 0)
        self.assertEqual(band.GetOverview(1).GetNoDataValue(), 0)
        ifd_main = int(band.GetMetadataItem('IFD_OFFSET', 'TIFF'))
        ifd_ovr0 = int(
            band.GetOverview(0).GetMetadataItem('IFD_OFFSET', 'TIFF')
        )
        ifd_ovr1 = int(
            band.GetOverview(1).GetMetadataItem('IFD_OFFSET', 'TIFF')
        )
        data_ovr1 = int(
            band.GetOverview(1).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
        )
        data_ovr0 = int(
            band.GetOverview(0).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
        )
        data_main = int(band.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        size_main = int(band.GetMetadataItem('BLOCK_SIZE_0_0', 'TIFF'))

      with gdal.VSIFile(dst_path, 'rb') as f:
        f.seek(data_main - 4)
        self.assertEqual(struct.unpack('<I', f.read(4))[0], size_main)
        f.seek(data_main + size_main - 4)
        first_trailer = f.read(4)
        second_trailer = f.read(4)
        self.assertEqual(first_trailer, second_trailer)

      self._assert_cog(dst_path, check_tiled=False)
      self.assertLess(ifd_main, ifd_ovr0)
      self.assertLess(ifd_ovr0, ifd_ovr1)
      self.assertLess(ifd_ovr1, data_ovr1)
      self.assertLess(data_ovr1, data_ovr0)
      self.assertLess(data_ovr0, data_main)

  # Upstream: test_tiff_write_88
  def test_copy_src_overviews_triggers_bigtiff_on_truncated_src(self) -> None:
    vsi_dir = self._vsimem_dir('write_88')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          src_path,
          60000,
          60000,
          1,
          options=['TILED=YES', 'SPARSE_OK=YES'],
      ) as src_ds:
        src_ds.BuildOverviews('NONE', overviewlist=[2, 4])
        ovr = src_ds.GetRasterBand(1).GetOverview(1)
        data = ovr.ReadRaster(0, 0, 128, 128)
        ovr.WriteRaster(0, 0, 128, 128, data)

      src_stat = gdal.VSIStatL(src_path)
      self.assertIsNotNone(src_stat)
      src_bytes = gcore_util.vsi_read_file_as_bytes(src_path, src_stat.size)
      gdal.FileFromMemBuffer(src_path, src_bytes[:-1])

      with (
          gdal.Open(src_path) as src_ds,
          gdal.config_options(
              {'GTIFF_DELETE_ON_ERROR': 'NO', 'CHECK_DISK_FREE_SPACE': 'NO'}
          ),
          gdal.quiet_errors(),
      ):
        with self.assertRaisesRegex(RuntimeError, r'Read failed|IReadBlock'):
          self.driver.CreateCopy(
              dst_path,
              src_ds,
              options=[
                  'TILED=YES',
                  'COPY_SRC_OVERVIEWS=YES',
                  'ENDIANNESS=LITTLE',
              ],
          )
      header = gcore_util.vsi_read_file_as_bytes(dst_path, 8)
      self.assertEqual(header[2], 43)
      self.assertEqual(struct.unpack('<I', header[4:8])[0], 8)

  # Upstream: test_tiff_write_89
  def test_jpeg_quality_with_mask_reduces_file_size(self) -> None:
    vsi_dir = self._vsimem_dir('write_89')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    sizes: list[int] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      for quality in (90, 75, 30):
        out_path = f'{vsi_dir}/q{quality}.tif'
        with self.driver.Create(
            out_path,
            1024,
            1024,
            3,
            options=[
                'COMPRESS=JPEG',
                'PHOTOMETRIC=YCBCR',
                f'JPEG_QUALITY={quality}',
            ],
        ) as ds:
          ds.CreateMaskBand(gdal.GMF_PER_DATASET)
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 1024, 1024, data)
          ds.GetRasterBand(1).GetMaskBand().Fill(255)
        sizes.append(gdal.VSIStatL(out_path).size)
    self.assertLess(sizes[1], sizes[0])
    self.assertLess(sizes[2], sizes[1])

  # Upstream: test_tiff_write_90
  def test_jpeg_quality_override_for_internal_overviews(self) -> None:
    vsi_dir = self._vsimem_dir('write_90')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    checksums: list[tuple[int, int, int]] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      for idx, quality in enumerate((90, 75, 75)):
        out_path = f'{vsi_dir}/ovr_{idx}.tif'
        with self.driver.Create(
            out_path,
            1024,
            1024,
            3,
            options=[
                'COMPRESS=JPEG',
                'PHOTOMETRIC=YCBCR',
                f'JPEG_QUALITY={quality}',
            ],
        ) as ds:
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 1024, 1024, data)
          ovr_q = 30 if idx == 2 else quality
          with gdal.config_option('JPEG_QUALITY_OVERVIEW', str(ovr_q)):
            ds.BuildOverviews('AVERAGE', overviewlist=[2, 4])
        with gdal.Open(out_path) as ds:
          band = ds.GetRasterBand(1)
          checksums.append((
              band.Checksum(),
              band.GetOverview(0).Checksum(),
              band.GetOverview(1).Checksum(),
          ))

    for level in range(3):
      self.assertNotEqual(checksums[0][level], checksums[1][level])
      self.assertNotEqual(checksums[0][level], checksums[2][level])
    self.assertEqual(checksums[1][0], checksums[2][0])
    self.assertNotEqual(checksums[1][1], checksums[2][1])
    self.assertNotEqual(checksums[1][2], checksums[2][2])

  # Upstream: test_tiff_write_90_webp
  @parameterized.named_parameters(
      ('external_ovr', True),
      ('internal_ovr', False),
  )
  def test_webp_level_propagation_and_override(
      self, external_ovr: bool
  ) -> None:
    vsi_dir = self._vsimem_dir(f'write_90_webp_{external_ovr}')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    checksums: list[tuple[int, int, int]] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster()
      for idx, quality in enumerate((90, 75, 75)):
        out_path = f'{vsi_dir}/webp_{idx}.tif'
        with contextlib.ExitStack() as stack:
          ds = stack.enter_context(
              self.driver.Create(
                  out_path,
                  512,
                  512,
                  3,
                  options=['COMPRESS=WEBP', f'WEBP_LEVEL={quality}'],
              )
          )
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 512, 512, data)
          opts = {'WEBP_LEVEL_OVERVIEW': str(30 if idx == 2 else quality)}
          if external_ovr:
            stack.close()
            ds = stack.enter_context(gdal.Open(out_path))
            opts['COMPRESS_OVERVIEW'] = 'WEBP'
          with gdal.config_options(opts):
            ds.BuildOverviews('AVERAGE', overviewlist=[2, 4])
        with gdal.Open(out_path) as ds:
          band = ds.GetRasterBand(1)
          checksums.append((
              band.Checksum(),
              band.GetOverview(0).Checksum(),
              band.GetOverview(1).Checksum(),
          ))

    for level in range(3):
      self.assertNotEqual(checksums[0][level], checksums[1][level])
      self.assertNotEqual(checksums[0][level], checksums[2][level])
    self.assertEqual(checksums[1][0], checksums[2][0])
    self.assertNotEqual(checksums[1][1], checksums[2][1])
    self.assertNotEqual(checksums[1][2], checksums[2][2])

  # Upstream: test_tiff_write_90_webp_lossless
  @parameterized.named_parameters(
      ('external_ovr', True),
      ('internal_ovr', False),
  )
  def test_webp_lossless_overview_override(self, external_ovr: bool) -> None:
    vsi_dir = self._vsimem_dir(f'write_90_webp_lossless_{external_ovr}')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    checksums: list[tuple[int, int]] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster()
      for idx in range(2):
        out_path = f'{vsi_dir}/webp_{idx}.tif'
        with contextlib.ExitStack() as stack:
          ds = stack.enter_context(
              self.driver.Create(
                  out_path, 512, 512, 3, options=['COMPRESS=WEBP']
              )
          )
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 512, 512, data)
          opts: dict[str, str] = {}
          if external_ovr:
            stack.close()
            ds = stack.enter_context(gdal.Open(out_path))
            opts['COMPRESS_OVERVIEW'] = 'WEBP'
          if idx == 1:
            opts['WEBP_LOSSLESS_OVERVIEW'] = 'YES'
          with gdal.config_options(opts):
            ds.BuildOverviews('AVERAGE', overviewlist=[2])
        with gdal.Open(out_path) as ds:
          band = ds.GetRasterBand(1)
          checksums.append((band.Checksum(), band.GetOverview(0).Checksum()))

    self.assertEqual(checksums[0][0], checksums[1][0])
    self.assertNotEqual(checksums[0][1], checksums[1][1])

  # Upstream: test_tiff_write_91
  def test_jpeg_quality_propagation_after_reopen(self) -> None:
    vsi_dir = self._vsimem_dir('write_91')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    checksums: dict[int, list[int]] = {}
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      for quality in (90, 75, 30):
        out_path = f'{vsi_dir}/q{quality}.tif'
        with self.driver.Create(
            out_path,
            1024,
            1024,
            3,
            options=[
                'COMPRESS=JPEG',
                'PHOTOMETRIC=YCBCR',
                f'JPEG_QUALITY={quality}',
            ],
        ) as ds:
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 1024, 1024, data)
        with (
            gdal.Open(out_path, gdal.GA_Update) as ds,
            gdal.config_option('JPEG_QUALITY_OVERVIEW', str(quality)),
        ):
          ds.BuildOverviews('NEAR', overviewlist=[2, 4])
        with gdal.Open(out_path) as ds:
          band = ds.GetRasterBand(1)
          checksums[quality] = [
              band.Checksum(),
              band.GetOverview(0).Checksum(),
              band.GetOverview(1).Checksum(),
          ]

    for a, b in ((75, 90), (75, 30), (90, 30)):
      for level in range(3):
        self.assertNotEqual(checksums[a][level], checksums[b][level])

  # Upstream: test_tiff_write_91_webp
  def test_webp_level_overview_after_reopen(self) -> None:
    vsi_dir = self._vsimem_dir('write_91_webp')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    checksums: dict[int, list[int]] = {}
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      for quality in (90, 75, 30):
        out_path = f'{vsi_dir}/q{quality}.tif'
        with self.driver.Create(
            out_path, 1024, 1024, 3, options=['COMPRESS=WEBP']
        ) as ds:
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 1024, 1024, data)
        with (
            gdal.Open(out_path, gdal.GA_Update) as ds,
            gdal.config_option('WEBP_LEVEL_OVERVIEW', str(quality)),
        ):
          ds.BuildOverviews('AVERAGE', overviewlist=[2, 4])
        with gdal.Open(out_path) as ds:
          band = ds.GetRasterBand(1)
          checksums[quality] = [
              band.Checksum(),
              band.GetOverview(0).Checksum(),
              band.GetOverview(1).Checksum(),
          ]

    for a, b in ((75, 90), (75, 30), (90, 30)):
      self.assertEqual(checksums[a][0], checksums[b][0])
      self.assertNotEqual(checksums[a][1], checksums[b][1])
      self.assertNotEqual(checksums[a][2], checksums[b][2])

  # Upstream: test_tiff_write_92
  def test_jpeg_quality_guessed_on_reopen_for_internal_overviews(self) -> None:
    vsi_dir = self._vsimem_dir('write_92')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    sizes: list[int] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      for idx, ovr_quality in enumerate((None, '30', '40')):
        out_path = f'{vsi_dir}/case_{idx}.tif'
        with self.driver.Create(
            out_path,
            1024,
            1024,
            3,
            options=[
                'COMPRESS=JPEG',
                'PHOTOMETRIC=YCBCR',
                'JPEG_QUALITY=30',
            ],
        ) as ds:
          for band_idx in (1, 2, 3):
            ds.GetRasterBand(band_idx).WriteRaster(0, 0, 1024, 1024, data)
        with (
            gdal.Open(out_path, gdal.GA_Update) as ds,
            gdal.config_option('JPEG_QUALITY_OVERVIEW', ovr_quality),
        ):
          self.assertEqual(
              ds.GetMetadataItem('JPEG_QUALITY', 'IMAGE_STRUCTURE'), '30'
          )
          ds.BuildOverviews('NEAR', overviewlist=[2, 4])
        sizes.append(gdal.VSIStatL(out_path).size)

    self.assertEqual(sizes[1], sizes[0])
    self.assertGreater(sizes[2], sizes[1])

  # Upstream: test_tiff_write_93
  def test_jpeg_quality_overview_external_overviews(self) -> None:
    vsi_dir = self._vsimem_dir('write_93')
    path = f'{vsi_dir}/base.tif'
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    sizes: list[int] = []
    with self._exceptions_enabled():
      with gdal.Open(utm_path) as src_ds:
        data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      with self.driver.Create(
          path,
          1024,
          1024,
          3,
          options=['COMPRESS=JPEG', 'PHOTOMETRIC=YCBCR'],
      ) as ds:
        for band_idx in (1, 2, 3):
          ds.GetRasterBand(band_idx).WriteRaster(0, 0, 1024, 1024, data)

      for quality in (90, 75, 30):
        ovr_path = f'{path}.ovr'
        if gdal.VSIStatL(ovr_path) is not None:
          gdal.Unlink(ovr_path)
        with (
            gdal.Open(path) as ds,
            gdal.config_options({
                'COMPRESS_OVERVIEW': 'JPEG',
                'JPEG_QUALITY_OVERVIEW': str(quality),
                'PHOTOMETRIC_OVERVIEW': 'YCBCR',
            }),
        ):
          ds.BuildOverviews('NEAR', overviewlist=[2, 4])
        sizes.append(gdal.VSIStatL(ovr_path).size)

    self.assertLess(sizes[1], sizes[0])
    self.assertLess(sizes[2], sizes[1])
    self.assertLess(sizes[2], 83000)

  # Upstream: test_tiff_write_94
  def test_createcopy_mask_to_jpeg_ycbcr(self) -> None:
    vsi_dir = self._vsimem_dir('write_94')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 1024, 1024, 3) as src_ds:
        src_ds.CreateMaskBand(gdal.GMF_PER_DATASET)
        src_ds.GetRasterBand(1).GetMaskBand().WriteRaster(
            0, 0, 1, 1, b'\xff', 1, 1
        )
      with gdal.Open(src_path) as src_ds:
        with self.driver.CreateCopy(
            dst_path,
            src_ds,
            options=[
                'COMPRESS=JPEG',
                'PHOTOMETRIC=YCBCR',
                'JPEG_QUALITY=30',
            ],
        ):
          pass
      with gdal.Open(dst_path) as ds:
        mask = ds.GetRasterBand(1).GetMaskBand()
        self.assertEqual(mask.Checksum(), 3)
        self.assertEqual(mask.ReadRaster(0, 0, 1, 1), b'\xff')

  # Upstream: test_tiff_write_95
  def test_copy_src_overviews_odd_dimensions_rounding(self) -> None:
    vsi_dir = self._vsimem_dir('write_95')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          src_path, 7171, 6083, options=['SPARSE_OK=YES']
      ) as src_ds:
        src_ds.BuildOverviews('NONE', overviewlist=[2, 4, 8, 16, 32, 64])
      with (
          gdal.Open(src_path) as src_ds,
          gdal.config_option('GTIFF_DONT_WRITE_BLOCKS', 'YES'),
      ):
        with self.driver.CreateCopy(
            dst_path, src_ds, options=['COPY_SRC_OVERVIEWS=YES']
        ) as ds:
          self.assertIsNotNone(ds)
          self.assertEqual(ds.GetRasterBand(1).GetOverviewCount(), 6)

  # Upstream: test_tiff_write_96, test_tiff_write_96_tiled_threads_nbits7_*
  @parameterized.named_parameters(
      ('default', (), 1, 8),
      (
          'tiled_threads_nbits7_nbands1',
          (
              'TILED=YES',
              'BLOCKXSIZE=16',
              'BLOCKYSIZE=32',
              'NUM_THREADS=ALL_CPUS',
          ),
          1,
          7,
      ),
      (
          'tiled_threads_nbits7_nbands2',
          (
              'BIGTIFF=YES',
              'TILED=YES',
              'BLOCKXSIZE=16',
              'BLOCKYSIZE=32',
              'NUM_THREADS=ALL_CPUS',
          ),
          2,
          7,
      ),
  )
  def test_copy_src_overviews_with_internal_mask(
      self, other_options: tuple[str, ...], nbands: int, nbits: int
  ) -> None:
    if nbands > 1 and nbits < 8 and os.environ.get('GDAL_TEST_MSAN') == '1':
      # TODO: b/335317901 - Remove once upstream CopyImageryAndMask MSan fix
      # lands. Odd-bits CONTIG loads bands 0..n-2 into
      # uninitialized cache blocks and only fills the partial tile
      # (gtiffdataset_write.cpp:7252, gtiffoddbitsband.cpp:439; see
      # gtiffdataset_write_test.cc:2321).
      self.skipTest(
          'Partial odd-bits multi-band CONTIG copy reads uninit padding'
      )
    vsi_dir = self._vsimem_dir(
        f'write_96_{nbands}_{nbits}_{len(other_options)}'
    )
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          src_path, 100, 100, nbands, options=[f'NBITS={nbits}']
      ) as src_ds:
        src_ds.GetRasterBand(1).Fill(255 if nbits == 8 else 127)
        src_ds.CreateMaskBand(gdal.GMF_PER_DATASET)
        src_ds.GetRasterBand(1).GetMaskBand().WriteRaster(
            25, 25, 50, 50, b'\xff', 1, 1
        )
        src_ds.BuildOverviews('NEAR', overviewlist=[2, 4])

      def read_cs(ds: gdal.Dataset) -> list[int]:
        b = ds.GetRasterBand(1)
        return [
            b.Checksum(),
            b.GetMaskBand().Checksum(),
            b.GetOverview(0).Checksum(),
            b.GetOverview(0).GetMaskBand().Checksum(),
            b.GetOverview(1).Checksum(),
            b.GetOverview(1).GetMaskBand().Checksum(),
        ]

      with gdal.Open(src_path) as src_ds:
        expected = read_cs(src_ds)
        with self.driver.CreateCopy(
            dst_path,
            src_ds,
            options=[
                'COPY_SRC_OVERVIEWS=YES',
                'TILED=YES',
                *self._tsan_safe_options(other_options),
                f'NBITS={nbits}',
            ],
        ):
          pass

      with gdal.Open(dst_path) as ds:
        self.assertEqual(read_cs(ds), expected)
        self.assertEqual(
            ds.GetMetadataItem('HAS_USED_READ_ENCODED_API', '_DEBUG_'), '1'
        )

      with (
          gdal.config_option('GTIFF_HAS_OPTIMIZED_READ_MULTI_RANGE', 'YES'),
          gdal.Open(dst_path) as ds,
      ):
        self.assertEqual(read_cs(ds), expected)
        self.assertEqual(
            ds.GetMetadataItem('HAS_USED_READ_ENCODED_API', '_DEBUG_'), '0'
        )

      self._assert_cog(dst_path, check_tiled=False)

  # Upstream: test_tiff_write_ifd_offsets
  def test_strile_arrays_written_after_ifd(self) -> None:
    vsi_dir = self._vsimem_dir('ifd_offsets')
    out_path = f'{vsi_dir}/out.tif'
    mem_drv = gdal.GetDriverByName('MEM')

    def collect_offsets(ds: gdal.Dataset) -> tuple[int, ...]:
      band = ds.GetRasterBand(1)
      return (
          int(band.GetMetadataItem('IFD_OFFSET', 'TIFF')),
          int(band.GetMaskBand().GetMetadataItem('IFD_OFFSET', 'TIFF')),
          int(band.GetOverview(0).GetMetadataItem('IFD_OFFSET', 'TIFF')),
          int(band.GetOverview(1).GetMetadataItem('IFD_OFFSET', 'TIFF')),
          int(
              band.GetOverview(0)
              .GetMaskBand()
              .GetMetadataItem('IFD_OFFSET', 'TIFF')
          ),
          int(
              band.GetOverview(1)
              .GetMaskBand()
              .GetMetadataItem('IFD_OFFSET', 'TIFF')
          ),
      )

    with self._exceptions_enabled():
      with mem_drv.Create('', 100, 100) as src_small:
        src_small.CreateMaskBand(gdal.GMF_PER_DATASET)
        src_small.BuildOverviews('NEAR', overviewlist=[2, 4])
        with self.driver.CreateCopy(
            out_path,
            src_small,
            options=['COPY_SRC_OVERVIEWS=YES', 'TILED=YES', 'COMPRESS=LZW'],
        ) as ds:
          small_offsets = collect_offsets(ds)
      self.assertEqual(small_offsets, tuple(sorted(small_offsets)))
      self.assertLess(small_offsets[-1], 1100)

      with mem_drv.Create('', 4096, 4096) as src_large:
        src_large.CreateMaskBand(gdal.GMF_PER_DATASET)
        src_large.BuildOverviews('NEAR', overviewlist=[2, 4])
        with self.driver.CreateCopy(
            out_path,
            src_large,
            options=['COPY_SRC_OVERVIEWS=YES', 'TILED=YES', 'COMPRESS=LZW'],
        ) as ds:
          large_offsets = collect_offsets(ds)
      self.assertEqual(large_offsets, small_offsets)

      with self._capture_errors() as errors:
        with gdal.OpenEx(
            out_path,
            gdal.GA_Update,
            open_options=['IGNORE_COG_LAYOUT_BREAK=YES'],
        ) as ds:
          ds.GetRasterBand(1).Fill(0)
      self.assertEmpty(errors)
      header = gcore_util.vsi_read_file_as_bytes(out_path, 1000).decode(
          'latin1'
      )
      self.assertIn('KNOWN_INCOMPATIBLE_EDITION=NO\n ', header)

      with gdal.quiet_errors(), self._capture_errors() as errors:
        with gdal.OpenEx(
            out_path,
            gdal.GA_Update,
            open_options=['IGNORE_COG_LAYOUT_BREAK=YES'],
        ) as ds:
          ds.GetRasterBand(1).WriteRaster(0, 0, 1, 1, b'x')
      self.assertNotEmpty(errors)
      header = gcore_util.vsi_read_file_as_bytes(out_path, 1000).decode(
          'latin1'
      )
      self.assertIn('KNOWN_INCOMPATIBLE_EDITION=YES\n', header)

  # Upstream: test_tiff_write_97
  def test_pixel_is_point_copy_and_ignore_flag(self) -> None:
    vsi_dir = self._vsimem_dir('write_97')
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('byte_point.tif')) as src_ds:
        with gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'FALSE'):
          out1 = f'{vsi_dir}/out1.tif'
          with self.driver.CreateCopy(out1, src_ds) as ds:
            self.assertEqual(
                ds.GetGeoTransform(),
                (440690.0, 60.0, 0.0, 3751350.0, 0.0, -60.0),
            )
            self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

        out2 = f'{vsi_dir}/out2.tif'
        with gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'TRUE'):
          with self.driver.CreateCopy(out2, src_ds) as ds:
            self.assertEqual(
                ds.GetGeoTransform(),
                (440690.0, 60.0, 0.0, 3751350.0, 0.0, -60.0),
            )
            self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

      with gdal.Open(out2) as ds:
        self.assertEqual(
            ds.GetGeoTransform(), (440660.0, 60.0, 0.0, 3751380.0, 0.0, -60.0)
        )
        self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

  # Upstream: test_tiff_write_98
  def test_geomatrix_rotated_pixel_is_point(self) -> None:
    vsi_dir = self._vsimem_dir('write_98')
    out_path = f'{vsi_dir}/geomatrix.tif'
    with self._exceptions_enabled():
      with (
          gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'FALSE'),
          gdal.Open(gcore_util.GetTestFilePath('geomatrix.tif')) as src_ds,
          gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'TRUE'),
          self.driver.CreateCopy(out_path, src_ds) as ds,
      ):
        self.assertEqual(
            ds.GetGeoTransform(),
            (1841001.75, 1.5, -5.0, 1144003.25, -5.0, -1.5),
        )
        self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

      with (
          gdal.config_option('GTIFF_POINT_GEO_IGNORE', 'FALSE'),
          gdal.Open(out_path) as ds,
      ):
        self.assertEqual(
            ds.GetGeoTransform(), (1841003.5, 1.5, -5.0, 1144006.5, -5.0, -1.5)
        )
        self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

  # Upstream: test_tiff_write_tiepoints_pixelispoint
  @parameterized.named_parameters(
      ('default_shift', None, 0.5),
      ('ignore_point_geo', 'YES', 0.0),
  )
  def test_tiepoints_pixel_is_point(
      self, ignore_opt: str | None, expected_pix_line: float
  ) -> None:
    vsi_dir = self._vsimem_dir(f'tiepoints_{expected_pix_line}')
    out_path = f'{vsi_dir}/out.tif'
    src_path = gcore_util.GetTestFilePath('byte_gcp_pixelispoint.tif')
    with (
        self._exceptions_enabled(),
        gdal.config_option('GTIFF_POINT_GEO_IGNORE', ignore_opt),
    ):
      with gdal.Translate(out_path, src_path):
        pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')
        self.assertEqual(ds.GetGCPCount(), 4)
        gcp = ds.GetGCPs()[0]
        self.assertAlmostEqual(gcp.GCPPixel, expected_pix_line, places=5)
        self.assertAlmostEqual(gcp.GCPLine, expected_pix_line, places=5)
        self.assertAlmostEqual(gcp.GCPX, -180.0, places=5)
        self.assertAlmostEqual(gcp.GCPY, 90.0, places=5)
        self.assertAlmostEqual(gcp.GCPZ, 0.0, places=5)

  # Upstream: test_tiff_write_99
  def test_rgb_jpeg_in_tiff_createcopy(self) -> None:
    vsi_dir = self._vsimem_dir('write_99')
    out_path = f'{vsi_dir}/rgb_jpeg.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('rgbsmall.tif')) as src_ds:
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=JPEG']
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            tuple(ds.GetRasterBand(i + 1).Checksum() for i in range(3)),
            (21629, 21651, 21371),
        )

  # Upstream: test_tiff_write_100
  def test_two_band_jpeg_in_tiff(self) -> None:
    vsi_dir = self._vsimem_dir('write_100')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 16, 16, 2) as src_ds:
        src_ds.GetRasterBand(1).Fill(255)
      with gdal.Open(src_path) as src_ds:
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=JPEG']
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 3118)
        self.assertEqual(ds.GetRasterBand(2).Checksum(), 0)

  # Upstream: test_tiff_write_101
  def test_chunky_strip_read_support_from_envi_random_data(self) -> None:
    vsi_dir = self._vsimem_dir('write_101')
    bin_path = f'{vsi_dir}/rand.bin'
    hdr_path = f'{vsi_dir}/rand.hdr'
    rand_bytes = np.random.default_rng(42).bytes(10 * 1024 * 1024)
    gdal.FileFromMemBuffer(bin_path, rand_bytes)
    hdr = (
        'ENVI\n'
        'samples = 2500\n'
        'lines   = 4000\n'
        'bands   = 1\n'
        'header offset = 0\n'
        'file type = ENVI Standard\n'
        'data type = 1\n'
        'interleave = bsq\n'
        'byte order = 0\n'
        'map info = {UTM, 1, 1, 440720.000000, 3751320.000000, '
        '60.000000, 60.000000, 11, North}\n'
        'band names = {\n'
        'Band 1}'
    ).encode('ascii')
    gdal.FileFromMemBuffer(hdr_path, hdr)

    with self._exceptions_enabled(), gdal.Open(bin_path) as src_ds:
      expected_cs = src_ds.GetRasterBand(1).Checksum()
      for compression in ('DEFLATE', 'LZW', 'JPEG', 'PACKBITS', 'LZMA'):
        out_path = f'{vsi_dir}/out_{compression}.tif'
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                f'COMPRESS={compression}',
                'BLOCKXSIZE=2500',
                'BLOCKYSIZE=4000',
            ],
        ):
          pass
        with self._capture_errors() as errors, gdal.Open(out_path) as ds:
          cs = ds.GetRasterBand(1).Checksum()
        self.assertEmpty(errors, f'Unexpected error for {compression}')
        if compression != 'JPEG':
          self.assertEqual(cs, expected_cs, compression)

  # Upstream: test_tiff_write_102
  def test_compound_cs_report_toggle(self) -> None:
    vsi_dir = self._vsimem_dir('write_102')
    path = f'{vsi_dir}/compd_cs.tif'
    with self._exceptions_enabled():
      sr = osr.SpatialReference()
      sr.ImportFromEPSG(7401)
      expected_name = sr.GetAttrValue('COMPD_CS')
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetProjection(sr.ExportToWkt())
      with gdal.Open(path) as ds:
        wkt_compd = ds.GetProjectionRef()
      with (
          gdal.config_option('GTIFF_REPORT_COMPD_CS', 'NO'),
          gdal.Open(path) as ds,
      ):
        wkt_flat = ds.GetProjectionRef()

      self.assertTrue(wkt_compd.startswith('COMPD_CS'), wkt_compd)
      self.assertFalse(wkt_flat.startswith('COMPD_CS'), wkt_flat)
      sr2 = osr.SpatialReference()
      sr2.SetFromUserInput(wkt_compd)
      self.assertEqual(sr2.GetAttrValue('COMPD_CS'), expected_name)

  # Upstream: test_tiff_write_103
  def test_copy_src_overviews_from_external_ovr(self) -> None:
    vsi_dir = self._vsimem_dir('write_103')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with gdal.Translate(
          src_path,
          gcore_util.GetTestFilePath('rgbsmall.tif'),
          options='-outsize 260 260',
      ):
        pass
      with gdal.Open(src_path, gdal.GA_ReadOnly) as src_ds:
        src_ds.BuildOverviews('NEAREST', overviewlist=[2])
      self.assertIsNotNone(gdal.VSIStatL(f'{src_path}.ovr'))
      with gdal.Translate(
          dst_path, src_path, options='-co COPY_SRC_OVERVIEWS=YES'
      ):
        pass
      with gdal.Open(src_path) as src_ds, gdal.Open(dst_path) as dst_ds:
        self.assertEqual(
            dst_ds.GetRasterBand(1).GetOverview(0).Checksum(),
            src_ds.GetRasterBand(1).GetOverview(0).Checksum(),
        )

  # Upstream: test_tiff_write_104
  def test_spaf27_detailed_projection_linear_units(self) -> None:
    vsi_dir = self._vsimem_dir('write_104')
    dst_path = f'{vsi_dir}/spaf27.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('spaf27_correct.tif')) as src:
        with self.driver.CreateCopy(dst_path, src):
          pass
      with gdal.Open(dst_path) as ds:
        srs = osr.SpatialReference(ds.GetProjectionRef())
        self.assertAlmostEqual(
            srs.GetProjParm(osr.SRS_PP_FALSE_EASTING), 2000000.0, places=3
        )

  # Upstream: test_tiff_write_105
  def test_bug4468_update_pixel_preserves_checksum(self) -> None:
    vsi_dir = self._vsimem_dir('write_105')
    path = f'{vsi_dir}/bug4468.tif'
    gdal.FileFromMemBuffer(
        path,
        pathlib.Path(gcore_util.GetTestFilePath('bug4468.tif')).read_bytes(),
    )
    with self._exceptions_enabled():
      with gdal.Open(path, gdal.GA_Update) as ds:
        data = ds.ReadRaster(0, 0, 1, 1)
        ds.WriteRaster(0, 0, 1, 1, data)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 2923)

  # Upstream: test_tiff_write_direct_copy_jpeg
  @parameterized.named_parameters(
      (
          'byte_xmp_jpg_default',
          'gdrivers',
          'jpeg/byte_with_xmp.jpg',
          None,
          True,
      ),
      (
          'byte_xmp_jpg_by8',
          'gdrivers',
          'jpeg/byte_with_xmp.jpg',
          ('COMPRESS=JPEG', 'BLOCKYSIZE=8'),
          True,
      ),
      (
          'byte_xmp_jpg_by20',
          'gdrivers',
          'jpeg/byte_with_xmp.jpg',
          ('COMPRESS=JPEG', 'BLOCKYSIZE=20'),
          True,
      ),
      (
          'byte_xmp_jpg_tiled',
          'gdrivers',
          'jpeg/byte_with_xmp.jpg',
          ('COMPRESS=JPEG', 'TILED=YES', 'BLOCKYSIZE=16', 'BLOCKXSIZE=16'),
          True,
      ),
      ('albania_default', 'gcore', 'albania.jpg', None, False),
      (
          'albania_by260',
          'gcore',
          'albania.jpg',
          ('COMPRESS=JPEG', 'BLOCKYSIZE=260'),
          False,
      ),
      (
          'albania_by260_pixel',
          'gcore',
          'albania.jpg',
          ('COMPRESS=JPEG', 'BLOCKYSIZE=260', 'INTERLEAVE=PIXEL'),
          True,
      ),
      (
          'albania_by260_band',
          'gcore',
          'albania.jpg',
          ('COMPRESS=JPEG', 'BLOCKYSIZE=260', 'INTERLEAVE=BAND'),
          False,
      ),
      (
          'albania_tiled',
          'gcore',
          'albania.jpg',
          ('COMPRESS=JPEG', 'TILED=YES'),
          False,
      ),
      (
          'rgbsmall_rgb_by8',
          'gdrivers',
          'jpeg/rgbsmall_rgb.jpg',
          ('COMPRESS=JPEG', 'BLOCKYSIZE=8'),
          True,
      ),
  )
  def test_direct_copy_jpeg(
      self,
      pkg: str,
      rel_path: str,
      options: tuple[str, ...] | None,
      check_cs: bool,
  ) -> None:
    src_path = (
        gcore_util.GetTestFilePath(rel_path)
        if pkg == 'gcore'
        else gdrivers_util.GetTestFilePath(rel_path)
    )
    vsi_dir = self._vsimem_dir(self.id().rsplit('.', 1)[-1])
    out_path = f'{vsi_dir}/out.tif'
    opts = list(options) if options is not None else ['COMPRESS=JPEG']
    with self._exceptions_enabled():
      with gdal.Open(src_path) as src_ds:
        nbands = src_ds.RasterCount
        src_cs = [src_ds.GetRasterBand(i + 1).Checksum() for i in range(nbands)]
        with self.driver.CreateCopy(out_path, src_ds, options=opts):
          pass
      with gdal.Open(out_path) as out_ds:
        cs = [out_ds.GetRasterBand(i + 1).Checksum() for i in range(nbands)]
    if check_cs:
      self.assertEqual(cs, src_cs)
    else:
      for val in cs:
        self.assertNotEqual(val, 0)

  # Upstream: test_tiff_write_114
  def test_createcopy_interruption_fails_cleanly(self) -> None:
    vsi_dir = self._vsimem_dir('write_114')
    out_path = f'{vsi_dir}/interrupted.tif'
    cancelled: list[float] = []

    def cancel_cb(pct: float, unused_msg: str, unused_data: object) -> int:
      if pct > 0.2:
        cancelled.append(pct)
        return 0
      return 1

    with self._exceptions_enabled(), gdal.quiet_errors():
      with gdal.Open(gcore_util.GetTestFilePath('utmsmall.tif')) as src_ds:
        ds = self.driver.CreateCopy(
            out_path, src_ds, options=['BLOCKYSIZE=1'], callback=cancel_cb
        )
        if ds is not None:
          ds.Close()
        self.assertIsNone(ds)
    self.assertNotEmpty(cancelled)
    self.assertIsNone(gdal.VSIStatL(out_path))

  # Upstream: test_tiff_write_115, test_tiff_write_116
  @parameterized.named_parameters(
      ('pixel_interleave', 'PIXEL', ['COMPRESS=JPEG']),
      ('band_interleave', 'BAND', ['COMPRESS=JPEG', 'INTERLEAVE=BAND']),
  )
  def test_rgba_jpeg_compressed_tiff(
      self, expected_interleave: str, options: list[str]
  ) -> None:
    vsi_dir = self._vsimem_dir(f'rgba_jpeg_{expected_interleave}')
    out_path = f'{vsi_dir}/rgba.tif'
    with self._exceptions_enabled():
      with gdal.Open(
          gcore_util.GetTestFilePath('stefan_full_rgba.tif')
      ) as src_ds:
        with self.driver.CreateCopy(out_path, src_ds, options=options):
          pass
      self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'),
            expected_interleave,
        )
        expected_cs = [16404, 62700, 37913, 14174]
        for i in range(4):
          band = ds.GetRasterBand(i + 1)
          self.assertEqual(band.Checksum(), expected_cs[i])
          self.assertEqual(
              band.GetRasterColorInterpretation(), gdal.GCI_RedBand + i
          )

  # Upstream: test_tiff_write_117
  def test_rewrite_deflate_tile_multiple_of_1024(self) -> None:
    if not self._check_libtiff_at_least(4, 0, 3):
      self.fail('Expected libtiff >= 4.0.3 in Google3')
    vsi_dir = self._vsimem_dir('write_117')
    path = f'{vsi_dir}/tile_rewrite.tif'
    rng = np.random.default_rng(0)
    adjust = 1254
    tile0 = b'0' * (65536 - adjust) + rng.bytes(adjust)
    new_tile0 = rng.bytes(65536)

    with self._exceptions_enabled():
      with self.driver.Create(
          path, 512, 256, 2, options=['COMPRESS=DEFLATE', 'TILED=YES']
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 256, 256, tile0)
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).ReadRaster(0, 0, 256, 256)
        ds.GetRasterBand(1).WriteRaster(0, 0, 256, 256, new_tile0)
        ds.FlushCache()
        tile1 = ds.GetRasterBand(1).ReadRaster(256, 0, 256, 256)
      self.assertEqual(tile1, b'\x00' * 65536)

  # Upstream: test_tiff_write_rewrite_in_place_issue_gh_4538
  def test_rewrite_in_place_issue_gh_4538(self) -> None:
    if not self._check_libtiff_at_least(4, 3, 1):
      self.fail('Expected libtiff >= 4.3.1 in Google3')
    vsi_dir = self._vsimem_dir('gh_4538')
    path = f'{vsi_dir}/packbits.tif'
    x = ((144 * 128) // 2) - 645
    tail0 = bytes(i % 255 for i in range(144 * 128 - x))
    tail1 = bytes(i % 255 for i in range(144 * 128 - (x + 8)))
    block1_data = b'\x00' * (x + 8) + tail1
    block0_data = bytes(i % 255 for i in range(144 * 128))

    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          144 * 2,
          128,
          1,
          options=[
              'TILED=YES',
              'COMPRESS=PACKBITS',
              'BLOCKXSIZE=144',
              'BLOCKYSIZE=128',
          ],
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 144, 128, b'\x00' * x + tail0)
        ds.GetRasterBand(1).WriteRaster(144, 0, 144, 128, block1_data)
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).ReadRaster(144, 0, 144, 128)
        ds.GetRasterBand(1).WriteRaster(0, 0, 144, 128, block0_data)
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetRasterBand(1).ReadRaster(0, 0, 144, 128), block0_data
        )
        self.assertEqual(
            ds.GetRasterBand(1).ReadRaster(144, 0, 144, 128), block1_data
        )

  # Upstream: test_tiff_write_118, test_tiff_write_119, test_tiff_write_120
  def test_non_xml_and_xml_domain_metadata(self) -> None:
    vsi_dir = self._vsimem_dir('domain_md')
    with self._exceptions_enabled():
      p1 = f'{vsi_dir}/m118.tif'
      with self.driver.Create(p1, 1, 1) as ds:
        ds.SetMetadata('bla', 'foo')
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.GetMetadata('foo'), {})

      p2 = f'{vsi_dir}/m119.tif'
      with self.driver.Create(p2, 1, 1) as ds:
        ds.SetMetadata('foo=bar', 'foo')
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetMetadata('foo'), {'foo': 'bar'})

      p3 = f'{vsi_dir}/m120.tif'
      with self.driver.Create(p3, 1, 1) as ds:
        ds.SetMetadata('<foo/>', 'xml:foo')
      with gdal.Open(p3) as ds:
        self.assertEqual(ds.GetMetadata('xml:foo'), ['<foo/>'])

  # Upstream: test_tiff_write_121
  def test_copy_src_overviews_vrt_error_cases(self) -> None:
    vsi_dir = self._vsimem_dir('write_121')
    out_path = f'{vsi_dir}/out.tif'
    byte_path = gcore_util.GetTestFilePath('byte.tif')
    rgb_path = gcore_util.GetTestFilePath('rgbsmall.tif')
    vrts = [
        (
            '<VRTDataset rasterXSize="20" rasterYSize="20">'
            '<VRTRasterBand dataType="Byte" band="1">'
            f'<SimpleSource><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></SimpleSource>'
            '<Overview><SourceFilename relativeToVRT="0">non_existing'
            '</SourceFilename><SourceBand>1</SourceBand></Overview>'
            '</VRTRasterBand></VRTDataset>'
        ),
        (
            '<VRTDataset rasterXSize="20" rasterYSize="20">'
            '<VRTRasterBand dataType="Byte" band="1">'
            f'<SimpleSource><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></SimpleSource>'
            f'<Overview><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></Overview>'
            '</VRTRasterBand>'
            '<VRTRasterBand dataType="Byte" band="2">'
            f'<SimpleSource><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></SimpleSource>'
            '</VRTRasterBand></VRTDataset>'
        ),
        (
            '<VRTDataset rasterXSize="20" rasterYSize="20">'
            '<VRTRasterBand dataType="Byte" band="1">'
            f'<SimpleSource><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></SimpleSource>'
            f'<Overview><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></Overview>'
            '</VRTRasterBand>'
            '<VRTRasterBand dataType="Byte" band="2">'
            f'<SimpleSource><SourceFilename relativeToVRT="0">{byte_path}'
            '</SourceFilename><SourceBand>1</SourceBand></SimpleSource>'
            f'<Overview><SourceFilename relativeToVRT="0">{rgb_path}'
            '</SourceFilename><SourceBand>1</SourceBand></Overview>'
            '</VRTRasterBand></VRTDataset>'
        ),
    ]
    with self._exceptions_enabled():
      for idx, vrt_xml in enumerate(vrts):
        with self.subTest(case=idx):
          with gdal.Open(vrt_xml) as src_ds, gdal.quiet_errors():
            with self.assertRaisesRegex(RuntimeError, r'overview|COPY_SRC'):
              self.driver.CreateCopy(
                  out_path, src_ds, options=['COPY_SRC_OVERVIEWS=YES']
              )

  # Upstream: test_tiff_write_122
  def test_resolution_unit_asterisk_maps_to_unitless(self) -> None:
    vsi_dir = self._vsimem_dir('write_122')
    path = f'{vsi_dir}/resunit.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1, 1) as ds:
        ds.SetMetadata({'TIFFTAG_RESOLUTIONUNIT': '*'})
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_RESOLUTIONUNIT'), '1 (unitless)'
        )

  # Upstream: test_tiff_write_123
  def test_implicit_photometric_interpretation_and_no_pam(self) -> None:
    vsi_dir = self._vsimem_dir('write_123')
    src_path = f'{vsi_dir}/src.tif'
    copy_path = f'{vsi_dir}/copy.tif'

    with self._exceptions_enabled():
      with self.driver.Create(src_path, 1, 1, 5, gdal.GDT_Int16) as ds:
        ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_GreenBand)
        ds.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand)
        ds.GetRasterBand(3).SetColorInterpretation(gdal.GCI_BlueBand)
        ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_RedBand)
      self.assertIsNone(gdal.VSIStatL(f'{src_path}.aux.xml'))

      with gdal.Open(src_path) as src_ds:
        self.assertIsNone(
            src_ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
        )
        self.assertEqual(
            src_ds.GetMetadataItem('TIFFTAG_PHOTOMETRIC', '_DEBUG_'), '2'
        )
        self.assertEqual(
            src_ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
        )
        self.assertEqual(
            src_ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_Undefined
        )
        self.assertEqual(
            src_ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
        )
        self.assertEqual(
            src_ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,2'
        )
        with self.driver.CreateCopy(copy_path, src_ds):
          pass
      self.assertIsNone(gdal.VSIStatL(f'{copy_path}.aux.xml'))
      with gdal.Open(copy_path) as ds:
        self.assertIsNone(
            ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
        )
        self.assertEqual(
            ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_Undefined
        )
        self.assertEqual(
            ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
        )
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,2'
        )

      bgr_path = f'{vsi_dir}/bgr.tif'
      with self.driver.Create(bgr_path, 1, 1, 3, gdal.GDT_Byte) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_PHOTOMETRIC', '_DEBUG_'), '2'
        )
        self.assertIsNone(ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'))
        ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_BlueBand)
        ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_GreenBand)
        ds.GetRasterBand(3).SetColorInterpretation(gdal.GCI_RedBand)
      self.assertIsNone(gdal.VSIStatL(f'{bgr_path}.aux.xml'))
      with gdal.Open(bgr_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_PHOTOMETRIC', '_DEBUG_'), '1'
        )
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,0'
        )
        self.assertIsNotNone(
            ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_BlueBand
        )

      with gdal.config_option('GDAL_PAM_ENABLED', 'YES'):
        with gdal.Open(bgr_path) as ds:
          ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_RedBand)
        self.assertIsNotNone(gdal.VSIStatL(f'{bgr_path}.aux.xml'))
        with gdal.Open(bgr_path) as ds:
          self.assertEqual(
              ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
          )
          self.assertEqual(
              ds.GetRasterBand(2).GetColorInterpretation(), gdal.GCI_GreenBand
          )
          self.assertEqual(
              ds.GetRasterBand(3).GetColorInterpretation(), gdal.GCI_RedBand
          )

      bgr_base = f'{vsi_dir}/bgr_base.tif'
      with gdal.config_option('GDAL_PAM_ENABLED', 'YES'):
        with self.driver.Create(
            bgr_base, 1, 1, 3, options=['PROFILE=BASELINE']
        ) as ds:
          ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_BlueBand)
          ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_GreenBand)
          ds.GetRasterBand(3).SetColorInterpretation(gdal.GCI_RedBand)
        self.assertIsNotNone(gdal.VSIStatL(f'{bgr_base}.aux.xml'))
        with gdal.Open(bgr_base) as ds:
          self.assertIsNone(
              ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
          )
          self.assertEqual(
              ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_BlueBand
          )
          self.assertEqual(
              ds.GetRasterBand(2).GetColorInterpretation(), gdal.GCI_GreenBand
          )
          self.assertEqual(
              ds.GetRasterBand(3).GetColorInterpretation(), gdal.GCI_RedBand
          )

      rgba_path = f'{vsi_dir}/rgba.tif'
      with self.driver.Create(rgba_path, 1, 1, 4, gdal.GDT_Byte) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_PHOTOMETRIC', '_DEBUG_'), '2'
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
        )
        self.assertEqual(
            ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_AlphaBand
        )
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '2'
        )
        ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_Undefined)
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_PHOTOMETRIC', '_DEBUG_'), '1'
        )
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,0,2'
        )

      guua_path = f'{vsi_dir}/guua.tif'
      with self.driver.Create(guua_path, 1, 1, 4, gdal.GDT_Byte) as ds:
        ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_GrayIndex)
        ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_Undefined)
        ds.GetRasterBand(3).SetColorInterpretation(gdal.GCI_Undefined)
        ds.GetRasterBand(4).SetColorInterpretation(gdal.GCI_AlphaBand)
      self.assertIsNone(gdal.VSIStatL(f'{guua_path}.aux.xml'))
      with gdal.Open(guua_path) as ds:
        self.assertIsNone(
            ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_GrayIndex
        )
        self.assertEqual(
            ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_AlphaBand
        )

      rgb16_src = f'{vsi_dir}/rgb16_src.tif'
      rgb16_dst = f'{vsi_dir}/rgb16_dst.tif'
      with self.driver.Create(
          rgb16_src, 1, 1, 3, gdal.GDT_UInt16, options=['PHOTOMETRIC=RGB']
      ) as src_ds:
        with self.driver.CreateCopy(rgb16_dst, src_ds) as ds:
          self.assertEqual(
              ds.GetMetadataItem('TIFFTAG_PHOTOMETRIC', '_DEBUG_'), '2'
          )
          self.assertIsNone(
              ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_')
          )

      with gdal.GetDriverByName('MEM').Create('', 1, 1, 3) as mem_ds:
        rgb_mem = f'{vsi_dir}/rgb_mem.tif'
        with self.driver.CreateCopy(
            rgb_mem, mem_ds, options=['PHOTOMETRIC=RGB']
        ):
          pass
        with gdal.Open(rgb_mem) as ds:
          self.assertEqual(
              ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
          )

      with gdal.GetDriverByName('MEM').Create('', 1, 1, 5) as mem5:
        mem5.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand)
        rgbua = f'{vsi_dir}/rgbua.tif'
        with self.driver.CreateCopy(rgbua, mem5, options=['PHOTOMETRIC=RGB']):
          pass
        with gdal.Open(rgbua) as ds:
          self.assertEqual(
              ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
          )
          self.assertEqual(
              ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_Undefined
          )
          self.assertEqual(
              ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
          )

      undef_alpha = f'{vsi_dir}/undef_alpha.tif'
      with self.driver.Create(
          undef_alpha, 1, 1, 4, options=['PHOTOMETRIC=RGB', 'ALPHA=YES']
      ):
        pass
      with gdal.Open(undef_alpha, gdal.GA_Update) as ds:
        ds.GetRasterBand(4).SetColorInterpretation(gdal.GCI_Undefined)
      self.assertIsNone(gdal.VSIStatL(f'{undef_alpha}.aux.xml'))
      with gdal.Open(undef_alpha) as ds:
        self.assertEqual(
            ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_Undefined
        )

  # Upstream: test_tiff_write_RGBNir
  def test_rgb_nir_band_interpretation(self) -> None:
    vsi_dir = self._vsimem_dir('rgb_nir')
    out_path = f'{vsi_dir}/rgb_nir.tif'
    with self._exceptions_enabled():
      with self._capture_errors() as errors:
        with self.driver.Create(out_path, 1, 1, 4, gdal.GDT_Int16) as ds:
          ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_RedBand)
          ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_GreenBand)
          ds.GetRasterBand(3).SetColorInterpretation(gdal.GCI_BlueBand)
          ds.GetRasterBand(4).SetColorInterpretation(gdal.GCI_NIRBand)
      self.assertEmpty(errors)
      self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
        )
        self.assertEqual(
            ds.GetRasterBand(2).GetColorInterpretation(), gdal.GCI_GreenBand
        )
        self.assertEqual(
            ds.GetRasterBand(3).GetColorInterpretation(), gdal.GCI_BlueBand
        )
        self.assertEqual(
            ds.GetRasterBand(4).GetColorInterpretation(), gdal.GCI_NIRBand
        )

  # Upstream: test_tiff_write_124
  def test_palette_creation_error_cases(self) -> None:
    vsi_dir = self._vsimem_dir('write_124')
    path = f'{vsi_dir}/err.tif'
    with self._exceptions_enabled(), gdal.quiet_errors():
      with self.driver.Create(path, 1, 1, 3, gdal.GDT_Byte) as ds:
        with self.assertRaisesRegex(RuntimeError, 'band 1'):
          ds.GetRasterBand(2).SetColorTable(gdal.ColorTable())
        with self.assertRaisesRegex(RuntimeError, 'multi-sample'):
          ds.GetRasterBand(1).SetColorTable(gdal.ColorTable())

      with self.driver.Create(path, 1, 1, 1, gdal.GDT_UInt32) as ds:
        with self.assertRaisesRegex(RuntimeError, 'Byte or UInt16'):
          ds.GetRasterBand(1).SetColorTable(gdal.ColorTable())

      with self._capture_errors() as errors:
        with self.driver.Create(
            path,
            1,
            1,
            1,
            gdal.GDT_UInt32,
            options=['PHOTOMETRIC=PALETTE'],
        ):
          pass
      self.assertTrue(
          any('PHOTOMETRIC=PALETTE' in msg for _, _, msg in errors), errors
      )

  # Upstream: test_tiff_write_125
  def test_overflow_readblock_splitband_and_bitmap(self) -> None:
    vsi_dir = self._vsimem_dir('write_125')
    path = f'{vsi_dir}/huge.tif'
    with self._exceptions_enabled():
      for opts in (
          ['SPARSE_OK=YES', 'BLOCKYSIZE=5000', 'COMPRESS=LZW', 'BIGTIFF=NO'],
          [
              'NBITS=1',
              'SPARSE_OK=YES',
              'BLOCKYSIZE=5000',
              'COMPRESS=LZW',
              'BIGTIFF=NO',
          ],
      ):
        bands = 65535 if 'NBITS=1' not in opts else 1
        with self.driver.Create(path, 2147000000, 5000, bands, options=opts):
          pass
        with gdal.quiet_errors(), gdal.Open(path) as ds:
          with self.assertRaisesRegex(
              RuntimeError,
              r'overflow|alloc|IReadBlock|TIFFReadScanline|Invalid strip',
          ):
            ds.GetRasterBand(1).ReadBlock(0, 0)

  # Upstream: test_tiff_write_126
  def test_implicit_jpeg_overviews(self) -> None:
    vsi_dir = self._vsimem_dir('write_126')
    src_tif = gcore_util.GetTestFilePath('small_world.tif')
    vrt3_path = f'{vsi_dir}/small_world_400pct.vrt'
    vrt1_path = f'{vsi_dir}/small_world_400pct_1band.vrt'
    out_path = f'{vsi_dir}/out.tif'

    def band_xml(idx: int, interp: str) -> str:
      return (
          f'<VRTRasterBand dataType="Byte" band="{idx}">'
          f'<ColorInterp>{interp}</ColorInterp>'
          '<SimpleSource>'
          f'<SourceFilename relativeToVRT="0">{src_tif}</SourceFilename>'
          f'<SourceBand>{idx}</SourceBand>'
          '<SrcRect xOff="0" yOff="0" xSize="400" ySize="200"/>'
          '<DstRect xOff="0" yOff="0" xSize="1600" ySize="800"/>'
          '</SimpleSource></VRTRasterBand>'
      )

    vrt3_xml = (
        '<VRTDataset rasterXSize="1600" rasterYSize="800">'
        + band_xml(1, 'Red')
        + band_xml(2, 'Green')
        + band_xml(3, 'Blue')
        + '</VRTDataset>'
    )
    vrt1_xml = (
        '<VRTDataset rasterXSize="1600" rasterYSize="800">'
        + band_xml(1, 'Red')
        + '</VRTDataset>'
    )
    gdal.FileFromMemBuffer(vrt3_path, vrt3_xml.encode('ascii'))
    gdal.FileFromMemBuffer(vrt1_path, vrt1_xml.encode('ascii'))

    cases_3band = [
        (
            ['COMPRESS=JPEG', 'PHOTOMETRIC=YCBCR'],
            (48788, 56561, 56462),
            (61397, 2463, 2454, 2727),
            (29605, 33654, 34633),
            (10904, 10453, 10361),
        ),
        (
            ['COMPRESS=JPEG', 'PHOTOMETRIC=YCBCR', 'JPEGTABLESMODE=0'],
            (48788, 56561, 56462),
            (61397, 2463, 2454, 2727),
            (29605, 33654, 34633),
            (10904, 10453, 10361),
        ),
        (
            ['COMPRESS=JPEG', 'PHOTOMETRIC=YCBCR', 'TILED=YES'],
            (48788, 56561, 56462),
            (61397, 2463, 2454, 2727),
            (29605, 33654, 34633),
            (10904, 10453, 10361),
        ),
        (
            ['COMPRESS=JPEG', 'PHOTOMETRIC=YCBCR', 'BLOCKYSIZE=64'],
            (48788, 56561, 56462),
            (61397, 2463, 2454, 2727),
            (29605, 33654, 34633),
            (10904, 10453, 10361),
        ),
        (
            ['COMPRESS=JPEG'],
            (49887, 58937),
            (59311, 2826),
            (30829, 34806),
            (11664, 58937),
        ),
        (
            ['COMPRESS=JPEG', 'INTERLEAVE=BAND', 'TILED=YES'],
            (49887, 58937),
            (59311, 2826),
            (30829, 34806),
            (11664, 58937),
        ),
        (
            ['COMPRESS=JPEG', 'BLOCKYSIZE=8'],
            (49887, 58937),
            (59311, 2826),
            (30829, 34806),
            (11664, 58937),
        ),
    ]

    with self._exceptions_enabled():
      with gdal.Open(vrt3_path) as src_ds:
        for options, cs1, cs2, cs3, cs4 in cases_3band:
          # libjpeg-turbo reads JPEGMEM via getenv, not gdal.config_option.
          with mock.patch.dict(os.environ, {'JPEGMEM': '500M'}):
            with self.driver.CreateCopy(out_path, src_ds, options=options):
              pass
          with gdal.Open(out_path) as ds:
            band1 = ds.GetRasterBand(1)
            self.assertEqual(band1.GetOverviewCount(), 0)
            self.assertIn(band1.GetOverview(0).Checksum(), cs1)
            self.assertIn(ds.GetRasterBand(2).GetOverview(0).Checksum(), cs2)
            self.assertIn(band1.GetOverview(1).Checksum(), cs3)
            self.assertIn(band1.GetOverview(2).Checksum(), cs4)
            self.assertIsNone(band1.GetOverview(-1))
            self.assertIsNone(band1.GetOverview(3))
            ovr_data = (
                band1.GetOverview(1).GetDataset().ReadRaster(0, 0, 400, 200)
            )
            sub_data = ds.ReadRaster(0, 0, 1600, 800, 400, 200)
            self.assertEqual(ovr_data, sub_data)

      with gdal.Open(vrt1_path) as src1_ds:
        for options in (['COMPRESS=JPEG'], ['COMPRESS=JPEG', 'TILED=YES']):
          # libjpeg-turbo reads JPEGMEM via getenv, not gdal.config_option.
          with mock.patch.dict(os.environ, {'JPEGMEM': '500M'}):
            with self.driver.CreateCopy(out_path, src1_ds, options=options):
              pass
          with gdal.Open(out_path) as ds:
            band1 = ds.GetRasterBand(1)
            self.assertEqual(band1.GetOverviewCount(), 0)
            self.assertIn(band1.GetOverview(0).Checksum(), (49887, 58937))
            self.assertIn(band1.GetOverview(1).Checksum(), (30829, 34806))
            self.assertIn(band1.GetOverview(2).Checksum(), (11664, 58937))
            ovr_data = (
                band1.GetOverview(1).GetDataset().ReadRaster(0, 0, 400, 200)
            )
            sub_data = ds.ReadRaster(0, 0, 1600, 800, 400, 200)
            self.assertEqual(ovr_data, sub_data)

      split_src = f'{vsi_dir}/split_src.tif'
      with self.driver.Create(split_src, 8, 2001) as src_ds:
        src_ds.GetRasterBand(1).Fill(255)
      with gdal.Open(split_src) as src_ds:
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=JPEG', 'BLOCKYSIZE=2001']
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetBlockSize(), [8, 1])
        ovr_ds = ds.GetRasterBand(1).GetOverview(1).GetDataset()
        ovr_data = ovr_ds.ReadRaster(
            0, 0, ovr_ds.RasterXSize, ovr_ds.RasterYSize, 1, 1
        )
        sub_data = ds.ReadRaster(0, 0, ds.RasterXSize, ds.RasterYSize, 1, 1)
        self.assertEqual(ovr_data, sub_data)

      self.assertTrue(self._check_libtiff_at_least(4, 0, 4))
      sparse1 = f'{vsi_dir}/sparse1.tif'
      with self.driver.Create(
          sparse1, 1024, 1024, options=['COMPRESS=JPEG', 'SPARSE_OK=YES']
      ):
        pass
      with gdal.Open(sparse1) as ds:
        band1 = ds.GetRasterBand(1)
        self.assertIsNotNone(band1.GetOverview(0))
        self.assertIsNotNone(band1.GetMetadataItem('JPEGTABLES', 'TIFF'))
        self.assertIsNone(band1.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
        self.assertIsNone(band1.GetMetadataItem('BLOCK_SIZE_0_0', 'TIFF'))

      sparse2 = f'{vsi_dir}/sparse2.tif'
      with self.driver.Create(
          sparse2,
          1024,
          1024,
          3,
          options=['COMPRESS=JPEG', 'SPARSE_OK=YES', 'INTERLEAVE=BAND'],
      ) as ds:
        ds.GetRasterBand(3).Fill(0)
      with gdal.Open(sparse2) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetOverview(0).Checksum(), 0)

  # Upstream: test_tiff_write_127
  def test_set_and_unset_metadata_in_update_mode(self) -> None:
    vsi_dir = self._vsimem_dir('write_127')
    path = f'{vsi_dir}/md.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1):
        pass
      for on_band in (False, True):
        with gdal.Open(path, gdal.GA_Update) as ds:
          obj = ds.GetRasterBand(1) if on_band else ds
          obj.SetMetadata({'key': 'value'})
        with gdal.Open(path, gdal.GA_Update) as ds:
          obj = ds.GetRasterBand(1) if on_band else ds
          self.assertEqual(obj.GetMetadataItem('key'), 'value')
          obj.SetMetadata({})
        with gdal.Open(path, gdal.GA_Update) as ds:
          obj = ds.GetRasterBand(1) if on_band else ds
          self.assertEqual(obj.GetMetadata(), {})
          obj.SetMetadataItem('key', 'value')
        with gdal.Open(path, gdal.GA_Update) as ds:
          obj = ds.GetRasterBand(1) if on_band else ds
          self.assertEqual(obj.GetMetadataItem('key'), 'value')
          obj.SetMetadataItem('key', None)
        with gdal.Open(path) as ds:
          obj = ds.GetRasterBand(1) if on_band else ds
          self.assertEqual(obj.GetMetadata(), {})
        self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))

  # Upstream: test_tiff_write_128
  def test_lossless_copy_cmyk_jpeg_into_tiff(self) -> None:
    vsi_dir = self._vsimem_dir('write_128')
    src_path = gdrivers_util.GetTestFilePath('jpeg/rgb_ntf_cmyk.jpg')
    with self._exceptions_enabled():
      with gdal.config_option('GDAL_JPEG_TO_RGB', 'NO'):
        src_ds = gdal.Open(src_path)
      try:
        for label, opts, use_raw, same_ci in (
            ('implicit_cmyk', ['COMPRESS=JPEG'], True, True),
            (
                'explicit_cmyk',
                ['COMPRESS=JPEG', 'PHOTOMETRIC=CMYK'],
                True,
                True,
            ),
            (
                'minisblack',
                [
                    'COMPRESS=JPEG',
                    'PHOTOMETRIC=MINISBLACK',
                    'PROFILE=BASELINE',
                ],
                False,
                False,
            ),
        ):
          out_path = f'{vsi_dir}/{label}.tif'
          with self.driver.CreateCopy(out_path, src_ds, options=opts):
            pass
          open_path = f'GTIFF_RAW:{out_path}' if use_raw else out_path
          with gdal.Open(open_path) as ds:
            for i in range(4):
              src_band = src_ds.GetRasterBand(i + 1)
              dst_band = ds.GetRasterBand(i + 1)
              if same_ci:
                self.assertEqual(
                    dst_band.GetColorInterpretation(),
                    src_band.GetColorInterpretation(),
                )
              else:
                self.assertNotEqual(
                    dst_band.GetColorInterpretation(),
                    src_band.GetColorInterpretation(),
                )
              self.assertEqual(dst_band.Checksum(), src_band.Checksum())
      finally:
        src_ds.Close()

  # Upstream: test_tiff_write_129
  def test_guess_existing_jpeg_quality_on_reopen(self) -> None:
    vsi_dir = self._vsimem_dir('write_129')
    rgb_path = gcore_util.GetTestFilePath('rgbsmall.tif')
    with self._exceptions_enabled(), gdal.Open(rgb_path) as src_ds:
      data = src_ds.ReadRaster(0, 0, 32, 32)
      for jpegtablesmode in ('1', '3'):
        for photometric in ('RGB', 'YCBCR'):
          out_path = f'{vsi_dir}/jt{jpegtablesmode}_{photometric}.tif'
          checksums: list[int] = []
          for reopen in (False, True):
            with self.driver.Create(
                out_path,
                64,
                32,
                3,
                options=[
                    'COMPRESS=JPEG',
                    'TILED=YES',
                    'BLOCKXSIZE=32',
                    'BLOCKYSIZE=32',
                    'JPEG_QUALITY=50',
                    f'PHOTOMETRIC={photometric}',
                    f'JPEGTABLESMODE={jpegtablesmode}',
                ],
            ) as ds:
              ds.WriteRaster(0, 0, 32, 32, data)
              if not reopen:
                ds.WriteRaster(32, 0, 32, 32, data)
            if reopen:
              with gdal.Open(out_path, gdal.GA_Update) as ds:
                ds.WriteRaster(32, 0, 32, 32, data)
            prev_cache = gdal.GetCacheMax()
            try:
              gdal.SetCacheMax(0)
              with gdal.Open(out_path) as ds:
                checksums.append(ds.GetRasterBand(1).Checksum())
            finally:
              gdal.SetCacheMax(prev_cache)
          self.assertEqual(checksums[0], checksums[1])

  # Upstream: test_tiff_write_130
  @parameterized.named_parameters(
      ('unusual_jpegtable', 'byte_jpg_unusual_jpegtable.tif', 4771),
      ('tablesmodezero', 'byte_jpg_tablesmodezero.tif', 4743),
  )
  def test_jpeg_update_with_unusual_or_zero_tables(
      self, fixture: str, expected_initial_cs: int
  ) -> None:
    vsi_dir = self._vsimem_dir(f'write_130_{expected_initial_cs}')
    path = f'{vsi_dir}/{fixture}'
    gdal.FileFromMemBuffer(
        path, pathlib.Path(gcore_util.GetTestFilePath(fixture)).read_bytes()
    )
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        byte_data = src_ds.ReadRaster()
      with gdal.Open(path, gdal.GA_Update) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_initial_cs)
        ds.WriteRaster(0, 0, 20, 20, byte_data)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4743)

  # Upstream: test_tiff_write_131, test_tiff_write_131_level_9
  @parameterized.named_parameters(
      ('preset_1', 1),
      ('preset_9', 9),
  )
  def test_lzma_compression_presets(self, preset: int) -> None:
    vsi_dir = self._vsimem_dir(f'write_131_{preset}')
    out_path = f'{vsi_dir}/lzma.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        expected_arr = src_ds.ReadAsArray()
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=['COMPRESS=LZMA', f'LZMA_PRESET={preset}'],
        ) as ds:
          self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
        np.testing.assert_array_equal(ds.ReadAsArray(), expected_arr)

  # Upstream: test_tiff_write_132
  def test_internal_metadata_clears_pam_when_enabled(self) -> None:
    vsi_dir = self._vsimem_dir('write_132')
    path = f'{vsi_dir}/md.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      for use_dict in (False, True):
        with self.driver.Create(path, 1, 1):
          pass
        with gdal.Open(path) as ds:
          ds.SetMetadataItem('FOO', 'BAR')
          ds.GetRasterBand(1).SetMetadataItem('FOO', 'BAR')
        self.assertIsNotNone(gdal.VSIStatL(f'{path}.aux.xml'))

        with gdal.Open(path, gdal.GA_Update) as ds:
          if use_dict:
            ds.SetMetadata({'FOO': 'BAZ'})
            ds.GetRasterBand(1).SetMetadata({'FOO': 'BAZ'})
          else:
            ds.SetMetadataItem('FOO', 'BAZ')
            ds.GetRasterBand(1).SetMetadataItem('FOO', 'BAZ')
        self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))
        with gdal.Open(path) as ds:
          self.assertEqual(ds.GetMetadataItem('FOO'), 'BAZ')
          self.assertEqual(ds.GetRasterBand(1).GetMetadataItem('FOO'), 'BAZ')

  # Upstream: test_tiff_write_133
  def test_streamable_output_and_streaming_read(self) -> None:
    vsi_dir = self._vsimem_dir('write_133')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    big_path = f'{vsi_dir}/big.tif'

    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.SetFromUserInput('EPSG:32601')
      srs_wkt = srs.ExportToWkt()
      with self.driver.Create(
          src_path, 1024, 1000, 3, options=['STREAMABLE_OUTPUT=YES']
      ) as src_ds:
        src_ds.SetGeoTransform([1, 2, 0, 3, 0, -2])
        src_ds.SetProjection(srs_wkt)
        src_ds.SetMetadataItem('FOO', 'BAR')
        src_ds.GetRasterBand(1).SetNoDataValue(127)
        src_ds.GetRasterBand(1).Fill(64)
        src_ds.GetRasterBand(2).Fill(127)
        src_ds.GetRasterBand(3).Fill(184)
        src_ds.FlushCache()

        with gdal.quiet_errors():
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.SetProjection(srs_wkt)
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.SetGeoTransform([1, 2, 0, 3, 0, -4])
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.SetMetadataItem('FOO', 'BAZ')
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.SetMetadata({})
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.GetRasterBand(1).SetMetadataItem('FOO', 'BAZ')
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.GetRasterBand(1).SetMetadata({})
          with self.assertRaisesRegex(RuntimeError, 'streamed output file'):
            src_ds.GetRasterBand(1).SetNoDataValue(0)

      with gdal.Open(src_path) as src_ds:
        for copy_opts, mode in (
            (['STREAMABLE_OUTPUT=YES', 'BLOCKYSIZE=32'], 'pixel'),
            (['STREAMABLE_OUTPUT=YES', 'TILED=YES'], 'tiled'),
            (['STREAMABLE_OUTPUT=YES', 'INTERLEAVE=BAND'], 'band'),
            (['STREAMABLE_OUTPUT=YES', 'BIGTIFF=YES'], 'bigtiff'),
        ):
          with self.driver.CreateCopy(dst_path, src_ds, options=copy_opts):
            pass
          with gdal.config_option('TIFF_READ_STREAMING', 'YES'):
            with gdal.Open(dst_path) as ds:
              self.assertIsNone(ds.GetMetadataItem('UNORDERED_BLOCKS', 'TIFF'))
              if mode in ('pixel', 'tiled'):
                self.assertIn('32601', ds.GetProjectionRef())
                self.assertEqual(
                    ds.GetGeoTransform(), (1.0, 2.0, 0.0, 3.0, 0.0, -2.0)
                )
                self.assertEqual(ds.GetMetadataItem('FOO'), 'BAR')
              prev_cache = gdal.GetCacheMax()
              try:
                gdal.SetCacheMax(0)
                if mode == 'tiled':
                  for yb in range((1000 + 255) // 256):
                    y = 256 * yb
                    ys = min(256, 1000 - y)
                    for xb in range(4):
                      self.assertIsNotNone(ds.ReadRaster(256 * xb, y, 256, ys))
                elif mode == 'band':
                  for b in range(3):
                    for y in range(1000):
                      self.assertIsNotNone(
                          ds.GetRasterBand(b + 1).ReadRaster(0, y, 1024, 1)
                      )
                else:
                  for y in range(1000):
                    self.assertIsNotNone(ds.ReadRaster(0, y, 1024, 1))
              finally:
                gdal.SetCacheMax(prev_cache)
              if mode == 'pixel':
                ds.FlushCache()
                with (
                    gdal.quiet_errors(),
                    self.assertRaisesRegex(
                        RuntimeError, r'backward read not supported|STREAM'
                    ),
                ):
                  ds.ReadRaster(0, 0, 1024, 1)

        with gdal.quiet_errors():
          with self.assertRaisesRegex(RuntimeError, r'uncompressed|COMPRESS'):
            self.driver.CreateCopy(
                dst_path,
                src_ds,
                options=['STREAMABLE_OUTPUT=YES', 'COMPRESS=DEFLATE'],
            )
          # GTiff Create()/CreateCopy() return nullptr without CPLError when
          # STREAMABLE_OUTPUT=YES fails to open the target file.
          self.assertIsNone(
              self.driver.Create(
                  '/foo/bar',
                  1024,
                  1000,
                  3,
                  options=['STREAMABLE_OUTPUT=YES', 'BLOCKYSIZE=1'],
              )
          )
          self.assertIsNone(
              self.driver.CreateCopy(
                  '/foo/bar', src_ds, options=['STREAMABLE_OUTPUT=YES']
              )
          )

      with (
          gdal.config_option('TIFF_READ_STREAMING', 'YES'),
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'IFD|stream'),
      ):
        gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

      with self.driver.Create(
          big_path, 1024, 1000, 3, options=['BIGTIFF=YES']
      ) as ds:
        ds.GetRasterBand(1).Fill(0)
        ds.FlushCache()
        ds.SetGeoTransform([1, 2, 0, 3, 0, -2])
      with (
          gdal.config_option('TIFF_READ_STREAMING', 'YES'),
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'IFD|stream'),
      ):
        gdal.Open(big_path)

      unord_path = f'{vsi_dir}/unordered.tif'
      row_bytes = b'a' * (3 * 1024)
      with self.driver.Create(
          unord_path, 1024, 1000, 3, options=['BLOCKYSIZE=1']
      ) as ds:
        for y in range(1000):
          ds.WriteRaster(0, 999 - y, 1024, 1, row_bytes)
          ds.FlushCache()
      with (
          gdal.config_option('TIFF_READ_STREAMING', 'YES'),
          gdal.quiet_errors(),
          gdal.Open(unord_path) as ds,
      ):
        self.assertEqual(ds.GetMetadataItem('UNORDERED_BLOCKS', 'TIFF'), 'YES')
        prev_cache = gdal.GetCacheMax()
        try:
          gdal.SetCacheMax(0)
          for y in range(1000):
            self.assertEqual(ds.ReadRaster(0, 999 - y, 1024, 1), row_bytes)
        finally:
          gdal.SetCacheMax(prev_cache)

      for opts, args in (
          (
              ['STREAMABLE_OUTPUT=YES', 'BLOCKYSIZE=1'],
              (0, 999, 1024, 1, row_bytes),
          ),
          (
              ['STREAMABLE_OUTPUT=YES', 'TILED=YES'],
              (256, 256, 256, 256, b'a' * (3 * 256 * 256)),
          ),
      ):
        err_path = f'{vsi_dir}/bad_order.tif'
        with gdal.quiet_errors():
          with self.driver.Create(err_path, 1024, 1000, 3, options=opts) as ds:
            with self._capture_errors() as errors:
              try:
                ds.WriteRaster(*args)
                ds.FlushCache()
              except RuntimeError as exc:
                errors.append((gdal.CE_Failure, 0, str(exc)))
          self.assertTrue(
              any(
                  err_cls == gdal.CE_Failure and 'Attempt to write block' in msg
                  for err_cls, _, msg in errors
              ),
              errors,
          )

  # Upstream: test_tiff_write_134
  def test_discard_lsb_across_types_and_nodata(self) -> None:
    vsi_dir = self._vsimem_dir('write_134')
    path = f'{vsi_dir}/lsb.tif'
    with self._exceptions_enabled():
      for interleave in ('BAND', 'PIXEL'):
        with self.driver.Create(
            path,
            1,
            1,
            3,
            options=['DISCARD_LSB=0,1,3', f'INTERLEAVE={interleave}'],
        ) as ds:
          for b in (1, 2, 3):
            ds.GetRasterBand(b).Fill(127)
        with gdal.Open(path) as ds:
          vals = [
              struct.unpack('B', ds.GetRasterBand(b).ReadRaster())[0]
              for b in (1, 2, 3)
          ]
          self.assertEqual(vals, [127, 126, 128])

      src_path = f'{vsi_dir}/src.tif'
      with self.driver.Create(src_path, 1, 1, 3) as src_ds:
        src_ds.GetRasterBand(1).Fill(127)
        src_ds.GetRasterBand(2).Fill(127)
        src_ds.GetRasterBand(3).Fill(255)
      with gdal.Open(src_path) as src_ds:
        with self.driver.CreateCopy(
            path, src_ds, options=['DISCARD_LSB=0,1,3']
        ):
          pass
      with gdal.Open(path) as ds:
        vals = [
            struct.unpack('B', ds.GetRasterBand(b).ReadRaster())[0]
            for b in (1, 2, 3)
        ]
        self.assertEqual(vals, [127, 126, 255])

      for dt, fmt, pairs in (
          (
              gdal.GDT_Byte,
              'B',
              ((0, 0), (1, 0), (2, 0), (3, 0), (4, 8), (254, 255), (255, 255)),
          ),
          (
              gdal.GDT_Int16,
              'h',
              (
                  (-32768, -32768),
                  (-32767, -32768),
                  (-8, -8),
                  (-1, -8),
                  (0, 0),
                  (3, 0),
                  (4, 8),
                  (32766, 32760),
                  (32767, 32760),
              ),
          ),
          (
              gdal.GDT_UInt16,
              'H',
              ((0, 0), (3, 0), (4, 8), (8, 8), (65534, 65528), (65535, 65528)),
          ),
      ):
        for inval, expected_val in pairs:
          for interleave in ('BAND', 'PIXEL'):
            with self.driver.Create(
                path,
                1,
                1,
                2,
                dt,
                options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
            ) as ds:
              ds.GetRasterBand(1).Fill(inval)
            with gdal.Open(path) as ds:
              got = struct.unpack(fmt, ds.GetRasterBand(1).ReadRaster())[0]
              self.assertEqual(got, expected_val)

      all_dts = (
          gdal.GDT_Byte,
          gdal.GDT_Int16,
          gdal.GDT_UInt16,
          gdal.GDT_Int32,
          gdal.GDT_UInt32,
          gdal.GDT_Float32,
          gdal.GDT_Float64,
      )
      for interleave in ('BAND', 'PIXEL'):
        for dt in all_dts:
          with self.driver.Create(
              path,
              1,
              1,
              3,
              dt,
              options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
          ) as ds:
            ds.GetRasterBand(1).Fill(-127 if dt == gdal.GDT_Int16 else 127)
            ds.GetRasterBand(2).Fill(123)
            ds.GetRasterBand(3).Fill(127)
          with gdal.Open(path) as ds:
            vals = [
                struct.unpack(
                    'h',
                    ds.GetRasterBand(b).ReadRaster(
                        0, 0, 1, 1, 1, 1, gdal.GDT_Int16
                    ),
                )[0]
                for b in (1, 2, 3)
            ]
            if dt in (gdal.GDT_Float32, gdal.GDT_Float64):
              self.assertEqual(vals, [127, 123, 127])
            elif dt == gdal.GDT_Int16:
              self.assertEqual(vals, [-128, 120, 128])
            else:
              self.assertEqual(vals, [128, 120, 128])

          with self.driver.Create(
              path,
              1,
              1,
              2,
              dt,
              options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
          ) as ds:
            ds.GetRasterBand(1).SetNoDataValue(127)
            ds.GetRasterBand(1).Fill(127)
          with gdal.Open(path) as ds:
            self.assertEqual(
                struct.unpack(
                    'B',
                    ds.GetRasterBand(1).ReadRaster(
                        0, 0, 1, 1, 1, 1, gdal.GDT_Byte
                    ),
                )[0],
                127,
            )

          with self.driver.Create(
              path,
              1,
              1,
              2,
              dt,
              options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
          ) as ds:
            ds.GetRasterBand(1).SetNoDataValue(0)
            ds.GetRasterBand(1).Fill(1)
          with gdal.Open(path) as ds:
            val = struct.unpack(
                'B',
                ds.GetRasterBand(1).ReadRaster(0, 0, 1, 1, 1, 1, gdal.GDT_Byte),
            )[0]
            self.assertEqual(
                val, 1 if dt in (gdal.GDT_Float32, gdal.GDT_Float64) else 8
            )

          with self.driver.Create(
              path,
              1,
              1,
              2,
              dt,
              options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
          ) as ds:
            ds.GetRasterBand(1).SetNoDataValue(127.5)
            ds.GetRasterBand(1).Fill(127)
          with gdal.Open(path) as ds:
            self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 127.5)
            val = struct.unpack(
                'B',
                ds.GetRasterBand(1).ReadRaster(0, 0, 1, 1, 1, 1, gdal.GDT_Byte),
            )[0]
            self.assertEqual(
                val, 127 if dt in (gdal.GDT_Float32, gdal.GDT_Float64) else 128
            )

        for dt in (gdal.GDT_Float32, gdal.GDT_Float64):
          with self.driver.Create(
              path,
              1,
              1,
              2,
              dt,
              options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
          ) as ds:
            ds.GetRasterBand(1).Fill(-0.3)
          with gdal.Open(path) as ds:
            val = struct.unpack(
                'd',
                ds.GetRasterBand(1).ReadRaster(
                    0, 0, 1, 1, 1, 1, gdal.GDT_Float64
                ),
            )[0]
            self.assertNotEqual(val, -0.3)
            self.assertAlmostEqual(val, -0.3, delta=1e-5)

          with self.driver.Create(
              path,
              1,
              1,
              2,
              dt,
              options=['DISCARD_LSB=3', f'INTERLEAVE={interleave}'],
          ) as ds:
            ds.GetRasterBand(1).Fill(float('nan'))
          with gdal.Open(path) as ds:
            val = struct.unpack(
                'f',
                ds.GetRasterBand(1).ReadRaster(
                    0, 0, 1, 1, 1, 1, gdal.GDT_Float32
                ),
            )[0]
            self.assertTrue(math.isnan(val))

      for opts in (
          ['DISCARD_LSB=1', 'PHOTOMETRIC=PALETTE'],
          ['DISCARD_LSB=1,2'],
          ['DISCARD_LSB=1', 'NBITS=7'],
      ):
        with self._capture_errors() as errors:
          try:
            with self.driver.Create(path, 1, 1, options=opts):
              pass
          except RuntimeError as exc:
            errors.append((gdal.CE_Failure, 0, str(exc)))
        self.assertTrue(
            any(
                err_cls == gdal.CE_Warning and 'DISCARD_LSB ignored' in msg
                for err_cls, _, msg in errors
            ),
            errors,
        )

  # Upstream: test_tiff_write_135
  def test_clear_gcps_and_replace_with_geotransform(self) -> None:
    vsi_dir = self._vsimem_dir('write_135')
    path = f'{vsi_dir}/gcps.tif'
    with (
        self._exceptions_enabled(),
        gdal.Open(gcore_util.GetTestFilePath('gcps.vrt')) as src_ds,
    ):
      for double_clear, set_gt in (
          (False, False),
          (True, False),
          (False, True),
      ):
        with self.driver.CreateCopy(path, src_ds):
          pass
        with gdal.Open(path, gdal.GA_Update) as ds:
          ds.SetGCPs([], '')
          if double_clear:
            ds.SetGCPs([], '')
          if set_gt:
            ds.SetGeoTransform([1, 2, 3, 4, 5, -6])
            srs = osr.SpatialReference()
            srs.SetFromUserInput('EPSG:32601')
            ds.SetProjection(srs.ExportToWkt())
        with gdal.Open(path) as ds:
          self.assertFalse(ds.GetGCPs())
          if set_gt:
            self.assertEqual(ds.GetGeoTransform(), (1, 2, 3, 4, 5, -6))
            self.assertIn('32601', ds.GetProjectionRef())
          else:
            self.assertEqual(ds.GetGCPProjection(), '')

  # Upstream: test_tiff_write_136
  def test_single_strip_monobit_deflate(self) -> None:
    vsi_dir = self._vsimem_dir('write_136')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 8, 2001) as src_ds:
        src_ds.GetRasterBand(1).Fill(1)
      with gdal.Open(src_path) as src_ds:
        expected_cs = src_ds.GetRasterBand(1).Checksum()
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=['NBITS=1', 'COMPRESS=DEFLATE', 'BLOCKYSIZE=2001'],
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)

  # Upstream: test_tiff_write_137
  def test_multithreaded_writing(self) -> None:
    vsi_dir = self._vsimem_dir('write_137')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 4000, 4000) as src_ds:
        src_ds.GetRasterBand(1).Fill(1)
      with gdal.Open(src_path) as src_ds:
        data = src_ds.GetRasterBand(1).ReadRaster()
        expected_cs = src_ds.GetRasterBand(1).Checksum()
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=self._tsan_safe_options([
                'BLOCKYSIZE=16',
                'COMPRESS=DEFLATE',
                'NUM_THREADS=ALL_CPUS',
            ]),
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)

      with self.driver.Create(
          out_path,
          4000,
          4000,
          1,
          options=self._tsan_safe_options(
              ['BLOCKYSIZE=16', 'COMPRESS=DEFLATE', 'NUM_THREADS=ALL_CPUS']
          ),
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 4000, 4000, data)
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)

      with self.driver.Create(
          out_path,
          4000,
          4000,
          options=[
              'TILED=YES',
              'COMPRESS=DEFLATE',
              'PREDICTOR=2',
              'SPARSE_OK=YES',
          ],
      ):
        pass
      with gdal.OpenEx(
          out_path,
          gdal.OF_UPDATE,
          open_options=self._tsan_safe_options(['NUM_THREADS=4']),
      ) as ds:
        ds.GetRasterBand(1).Fill(1)
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)

      with self.driver.Create(
          out_path,
          4000,
          4000,
          options=self._tsan_safe_options([
              'BLOCKYSIZE=3999',
              'COMPRESS=DEFLATE',
              'NUM_THREADS=4',
          ]),
      ) as ds:
        ds.WriteRaster(0, 0, 1, 1, b'A')
        ds.FlushCache()
        self.assertEqual(ds.ReadRaster(0, 0, 1, 1), b'A')

      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=self._tsan_safe_options([
                'BLOCKYSIZE=20',
                'COMPRESS=DEFLATE',
                'NUM_THREADS=ALL_CPUS',
            ]),
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  # Upstream: test_tiff_write_138
  def test_pixel_interleave_single_tile_write(self) -> None:
    vsi_dir = self._vsimem_dir('write_138')
    path = f'{vsi_dir}/single_write.tif'
    sat_path = f'{vsi_dir}/saturate.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 10, 1, 3, options=['COMPRESS=DEFLATE']
      ) as ds:
        for b in (1, 2, 3):
          ds.GetRasterBand(b).WriteRaster(
              0, 0, 10, 1, b'A', buf_xsize=1, buf_ysize=1
          )
          ds.GetRasterBand(b).FlushCache()
      self.assertEqual(gdal.VSIStatL(path).size, 181)

      prev_cache = gdal.GetCacheMax()
      try:
        gdal.SetCacheMax(1000000)
        with self.driver.Create(sat_path, gdal.GetCacheMax(), 1):
          pass
        with self.driver.Create(
            path, 10, 1, 3, options=['COMPRESS=DEFLATE']
        ) as ds:
          for b in (1, 2, 3):
            ds.GetRasterBand(b).WriteRaster(
                0, 0, 10, 1, b'A', buf_xsize=1, buf_ysize=1
            )
          with gdal.Open(sat_path) as tmp_ds:
            tmp_ds.GetRasterBand(1).Checksum()
        self.assertEqual(gdal.VSIStatL(path).size, 181)
      finally:
        gdal.SetCacheMax(prev_cache)

  # Upstream: test_tiff_write_139
  def test_predictor_2_and_3_endianness(self) -> None:
    vsi_dir = self._vsimem_dir('write_139')
    path = f'{vsi_dir}/pred.tif'
    self.assertTrue(self._check_libtiff_at_least(4, 0, 6))
    with self._exceptions_enabled():
      byte_ref = struct.pack('B' * 4, 255, 0, 255, 0)
      for nbands in (1, 3, 4):
        with self.driver.Create(
            path, 4, 1, nbands, options=['PREDICTOR=2', 'COMPRESS=DEFLATE']
        ) as ds:
          for i in range(nbands):
            ds.GetRasterBand(i + 1).WriteRaster(0, 0, 4, 1, byte_ref)
        with gdal.Open(path) as ds:
          for i in range(nbands):
            self.assertEqual(ds.GetRasterBand(i + 1).ReadRaster(), byte_ref)

      endiannesses = ('NATIVE', 'INVERTED')
      for dt, ref_content in (
          (
              gdal.GDT_Int16,
              struct.pack('h' * 6, -32768, 32767, -32768, 32767, -32768, 32767),
          ),
          (gdal.GDT_UInt16, struct.pack('H' * 6, 0, 65535, 0, 65535, 0, 65535)),
          (
              gdal.GDT_UInt32,
              struct.pack('I' * 6, 0, 2000000000, 0, 2000000000, 0, 2000000000),
          ),
      ):
        for endianness in endiannesses:
          with self.driver.Create(
              path,
              6,
              1,
              1,
              dt,
              options=[
                  'PREDICTOR=2',
                  'COMPRESS=DEFLATE',
                  f'ENDIANNESS={endianness}',
              ],
          ) as ds:
            ds.GetRasterBand(1).WriteRaster(0, 0, 6, 1, ref_content)
          with gdal.Open(path) as ds:
            self.assertEqual(ds.GetRasterBand(1).ReadRaster(), ref_content)

      f64_ref = struct.pack('d' * 4, 1, -1e100, 1e10, -1e5)
      with self.driver.Create(
          path,
          4,
          1,
          1,
          gdal.GDT_Float64,
          options=['PREDICTOR=3', 'COMPRESS=DEFLATE'],
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 4, 1, f64_ref)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).ReadRaster(), f64_ref)

  # Upstream: test_tiff_write_140
  def test_set_multiple_alpha_bands_warns(self) -> None:
    vsi_dir = self._vsimem_dir('write_140')
    path = f'{vsi_dir}/alpha.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1, 5) as ds:
        ds.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand)
      self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
        )

      with self.driver.Create(path, 1, 1, 5) as ds:
        ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_AlphaBand)
        with self._capture_errors() as errors:
          self.assertEqual(
              ds.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand), 0
          )
        self.assertNotEmpty(errors)
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetRasterBand(2).GetColorInterpretation(), gdal.GCI_AlphaBand
        )
        self.assertEqual(
            ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
        )

      with self.driver.Create(path, 1, 1, 5, options=['ALPHA=YES']) as ds:
        with self._capture_errors() as errors:
          self.assertEqual(
              ds.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand), 0
          )
        self.assertTrue(any('ALPHA' in msg for _, _, msg in errors), errors)
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetRasterBand(2).GetColorInterpretation(), gdal.GCI_AlphaBand
        )
        self.assertEqual(
            ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
        )

  # Upstream: test_tiff_write_141
  def test_geotiff_keys_flavor_esri_pe(self) -> None:
    vsi_dir = self._vsimem_dir('write_141')
    path = f'{vsi_dir}/esri_pe.tif'
    with self._exceptions_enabled():
      sr = osr.SpatialReference()
      sr.ImportFromEPSG(3857)
      with self.driver.Create(
          path, 1, 1, options=['GEOTIFF_KEYS_FLAVOR=ESRI_PE']
      ) as ds:
        ds.SetProjection(sr.ExportToWkt())
      with gdal.Open(path) as ds:
        wkt = ds.GetProjectionRef()
      self.assertTrue(wkt.startswith('PROJCS["WGS 84 / Pseudo-Mercator"'), wkt)
      self.assertIn('EXTENSION["PROJ4"', wkt)

  # Upstream: test_tiff_write_142
  def test_pixel_is_point_without_srs(self) -> None:
    vsi_dir = self._vsimem_dir('write_142')
    src_path = f'{vsi_dir}/src.tif'
    dst_path = f'{vsi_dir}/dst.tif'
    with self._exceptions_enabled():
      with self.driver.Create(src_path, 1, 1) as ds:
        ds.SetMetadataItem('AREA_OR_POINT', 'Point')
        ds.SetGeoTransform([10, 1, 0, 100, 0, -1])
      with gdal.Open(src_path) as src_ds:
        with self.driver.CreateCopy(dst_path, src_ds):
          pass
      with gdal.Open(dst_path) as ds:
        self.assertEqual(
            ds.GetGeoTransform(), (10.0, 1.0, 0.0, 100.0, 0.0, -1.0)
        )
        self.assertEqual(ds.GetMetadataItem('AREA_OR_POINT'), 'Point')

  # Upstream: test_tiff_write_143
  def test_insufficient_free_space_check_fails(self) -> None:
    vsi_dir = self._vsimem_dir('write_143')
    with self._exceptions_enabled(), gdal.quiet_errors():
      with self.assertRaisesRegex(
          RuntimeError, r'Free disk space available is'
      ):
        self.driver.Create(f'{vsi_dir}/huge.tif', 1000000000, 1000000000)

  # Upstream: test_tiff_write_144
  def test_create_sparse_4gb_bigtiff_with_overviews(self) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    self._require_sparse_files(tmpdir)
    out_path = tmpdir / 'sparse_4gb.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          str(out_path), 20, 20, 1, options=['BIGTIFF=YES']
      ) as ds:
        ds.GetRasterBand(1).Fill(255)
      with open(out_path, 'rb+') as f:
        f.seek(4294967296, 0)
        f.write(b' ')
      with gdal.Open(str(out_path), gdal.GA_Update) as ds:
        ds.BuildOverviews('NEAR', [2])
      with gdal.Open(str(out_path)) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4873)
        self.assertEqual(ds.GetRasterBand(1).GetOverview(0).Checksum(), 1218)

  # Upstream: test_tiff_write_145
  @parameterized.named_parameters(
      (
          'bands_65536',
          1,
          1,
          65536,
          gdal.GDT_Byte,
          [],
          True,
          False,
          r'must be lesser or equal to 65535',
      ),
      (
          'bad_interleave',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['INTERLEAVE=foo'],
          True,
          False,
          r'INTERLEAVE=foo unsupported',
      ),
      (
          'bad_compress',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['COMPRESS=foo'],
          False,
          False,
          'COMPRESS=foo value not recognised',
      ),
      (
          'streamable_sparse',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['STREAMABLE_OUTPUT=YES', 'SPARSE_OK=YES'],
          True,
          False,
          r'Streaming not supported with SPARSE_OK',
      ),
      (
          'streamable_copy_ovr',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['STREAMABLE_OUTPUT=YES', 'COPY_SRC_OVERVIEWS=YES'],
          True,
          False,
          r'Streaming not supported',
      ),
      (
          'bigtiff_no_100k',
          100000,
          100000,
          1,
          gdal.GDT_Byte,
          ['BIGTIFF=NO'],
          True,
          True,
          r'BigTIFF is necessary',
      ),
      (
          'bad_endianness',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['ENDIANNESS=foo'],
          False,
          False,
          'ENDIANNESS=foo not supported',
      ),
      (
          'nbits_9_byte',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['NBITS=9'],
          False,
          False,
          'NBITS=9 is invalid for data type Byte',
      ),
      (
          'nbits_8_float32',
          1,
          1,
          1,
          gdal.GDT_Float32,
          ['NBITS=8'],
          False,
          False,
          'Only NBITS=16 is supported for data type Float32',
      ),
      (
          'nbits_8_uint16',
          1,
          1,
          1,
          gdal.GDT_UInt16,
          ['NBITS=8'],
          False,
          False,
          'NBITS=8 is invalid for data type UInt16',
      ),
      (
          'nbits_17_uint16',
          1,
          1,
          1,
          gdal.GDT_UInt16,
          ['NBITS=17'],
          False,
          False,
          'NBITS=17 is invalid for data type UInt16',
      ),
      (
          'nbits_16_uint32',
          1,
          1,
          1,
          gdal.GDT_UInt32,
          ['NBITS=16'],
          False,
          False,
          'NBITS=16 is invalid for data type UInt32',
      ),
      (
          'nbits_33_uint32',
          1,
          1,
          1,
          gdal.GDT_UInt32,
          ['NBITS=33'],
          False,
          False,
          'NBITS=33 is invalid for data type UInt32',
      ),
      (
          'ycbcr_no_jpeg',
          1,
          1,
          3,
          gdal.GDT_Byte,
          ['PHOTOMETRIC=YCBCR'],
          True,
          False,
          r'PHOTOMETRIC=YCBCR requires COMPRESS=JPEG',
      ),
      (
          'ycbcr_band_interleave',
          1,
          1,
          3,
          gdal.GDT_Byte,
          ['PHOTOMETRIC=YCBCR', 'COMPRESS=JPEG', 'INTERLEAVE=BAND'],
          True,
          False,
          r'PHOTOMETRIC=YCBCR requires INTERLEAVE=PIXEL',
      ),
      (
          'ycbcr_1band',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['PHOTOMETRIC=YCBCR', 'COMPRESS=JPEG'],
          True,
          False,
          r'PHOTOMETRIC=YCBCR not supported on a 1-band raster',
      ),
      (
          'bad_photometric',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['PHOTOMETRIC=foo'],
          False,
          False,
          'PHOTOMETRIC=foo value not recognised',
      ),
      (
          'rgb_1band',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['PHOTOMETRIC=RGB'],
          False,
          False,
          'PHOTOMETRIC=RGB value does not correspond to number of bands',
      ),
      (
          'tiled_bad_blocksize_1',
          1,
          1,
          1,
          gdal.GDT_Byte,
          ['TILED=YES', 'BLOCKSIZE=1', 'BLOCKYSIZE=1'],
          True,
          False,
          r'BLOCKYSIZE must be a multiple of 16',
      ),
  )
  def test_create_validation_warnings_and_errors(
      self,
      xsize: int,
      ysize: int,
      bands: int,
      datatype: int,
      creation_options: list[str],
      expected_failure: bool,
      use_tmp: bool,
      expected_msg: str,
  ) -> None:
    if use_tmp:
      out_path = str(pathlib.Path(self.create_tempdir().full_path) / 'out.tif')
    else:
      out_path = f'{self._vsimem_dir(self.id().rsplit(".", 1)[-1])}/out.tif'
    with self._exceptions_enabled(), self._capture_errors() as errors:
      if expected_failure:
        with (
            gdal.quiet_errors(),
            self.assertRaisesRegex(RuntimeError, expected_msg),
        ):
          self.driver.Create(
              out_path, xsize, ysize, bands, datatype, options=creation_options
          )
      else:
        with self.driver.Create(
            out_path, xsize, ysize, bands, datatype, options=creation_options
        ) as ds:
          self.assertIsNotNone(ds)
        self.assertTrue(
            any(
                err_cls == gdal.CE_Warning and expected_msg in msg
                for err_cls, _, msg in errors
            ),
            errors,
        )

  # Upstream: test_tiff_write_146
  def test_implicit_jpeg_overviews_rgba(self) -> None:
    vsi_dir = self._vsimem_dir('write_146')
    src_path = gcore_util.GetTestFilePath('stefan_full_rgba.tif')
    out_path = f'{vsi_dir}/rgba_ovr.tif'
    with self._exceptions_enabled():
      with gdal.Translate('', src_path, format='MEM') as tmp_ds:
        orig_stats = [
            tmp_ds.GetRasterBand(i + 1).ComputeStatistics(True)
            for i in range(4)
        ]
      with gdal.Translate(
          out_path, src_path, options='-outsize 1000% 1000% -co COMPRESS=JPEG'
      ):
        pass
      with gdal.Open(out_path) as out_ds:
        got_stats = [
            out_ds.GetRasterBand(i + 1).GetOverview(2).ComputeStatistics(True)
            for i in range(4)
        ]
      for i in range(4):
        if i == 2:
          continue
        for j in (2, 3):
          self.assertAlmostEqual(orig_stats[i][j], got_stats[i][j], delta=5.0)

  # Upstream: test_tiff_write_147, test_tiff_write_148
  def test_implicit_jpeg_overviews_cmyk(self) -> None:
    vsi_dir = self._vsimem_dir('write_147_148')
    src_path = gdrivers_util.GetTestFilePath('jpeg/rgb_ntf_cmyk.jpg')
    out_path = f'{vsi_dir}/cmyk.tif'
    with self._exceptions_enabled():
      with gdal.config_option('GDAL_JPEG_TO_RGB', 'NO'):
        with gdal.Translate('', src_path, format='MEM') as tmp_ds:
          orig_stats = [
              tmp_ds.GetRasterBand(i + 1).ComputeStatistics(True)
              for i in range(4)
          ]
        with gdal.Translate(
            out_path,
            src_path,
            options=(
                '-outsize 1000% 1000% -co COMPRESS=JPEG -co PHOTOMETRIC=CMYK'
            ),
        ):
          pass
      with gdal.Open(out_path) as out_ds:
        self.assertIsNone(out_ds.GetRasterBand(1).GetOverview(0))
      with gdal.Open(f'GTIFF_RAW:{out_path}') as out_ds:
        got_stats = [
            out_ds.GetRasterBand(i + 1).GetOverview(0).ComputeStatistics(True)
            for i in range(4)
        ]
      for i in range(4):
        for j in (2, 3):
          self.assertAlmostEqual(orig_stats[i][j], got_stats[i][j], delta=5.0)

  # Upstream: test_tiff_write_149
  def test_fill_missing_blocks_with_nodata_and_nbits12(self) -> None:
    vsi_dir = self._vsimem_dir('write_149')
    path = f'{vsi_dir}/nodata.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1) as ds:
        ds.GetRasterBand(1).SetNoDataValue(127)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 1)

      for extra in (['SPARSE_OK=YES'], [], ['INTERLEAVE=PIXEL']):
        opts = [
            'NBITS=12',
            'TILED=YES',
            'BLOCKXSIZE=16',
            'BLOCKYSIZE=16',
            *(
                ['INTERLEAVE=BAND', *extra]
                if 'INTERLEAVE=PIXEL' not in extra
                else extra
            ),
        ]
        with self.driver.Create(
            path, 40, 30, 2, gdal.GDT_UInt16, options=opts
        ) as ds:
          ds.GetRasterBand(1).SetNoDataValue(127)
          ds.GetRasterBand(2).SetNoDataValue(127)
        with gdal.Open(path) as ds:
          self.assertEqual(ds.GetRasterBand(1).Checksum(), 13626)

  # Upstream: test_tiff_write_150
  def test_failure_loading_bad_offset_tile_in_update(self) -> None:
    vsi_dir = self._vsimem_dir('write_150')
    path = f'{vsi_dir}/bad_offset.tif'
    gdal.FileFromMemBuffer(
        path,
        pathlib.Path(
            gcore_util.GetTestFilePath('tiled_bad_offset.tif')
        ).read_bytes(),
    )
    with self._exceptions_enabled(), gdal.quiet_errors():
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).Fill(0)
        with self.assertRaisesRegex(RuntimeError, r'offset|Tile|Seek|Read'):
          ds.FlushCache()

  # Upstream: test_tiff_write_151
  def test_write_block_more_than_10_bands(self) -> None:
    vsi_dir = self._vsimem_dir('write_151')
    path = f'{vsi_dir}/bands11.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1, 11):
        pass
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).Fill(1)
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.GetRasterBand(1).Checksum()
        ds.GetRasterBand(2).Fill(1)
        ds.GetRasterBand(3).Fill(1)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 1)
        self.assertEqual(ds.GetRasterBand(2).Checksum(), 1)
        self.assertEqual(ds.GetRasterBand(3).Checksum(), 1)

  # Upstream: test_tiff_write_152
  def test_flush_blocks_contig_multiband_nbits2(self) -> None:
    vsi_dir = self._vsimem_dir('write_152')
    path = f'{vsi_dir}/nbits2.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1, 2, options=['NBITS=2']) as ds:
        ds.GetRasterBand(2).SetNoDataValue(3)
        ds.GetRasterBand(2).Fill(1)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 0)
        self.assertEqual(ds.GetRasterBand(2).Checksum(), 1)

  # Upstream: test_tiff_write_153
  def test_empty_blocks_written_sparse_on_disk(self) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    self._require_sparse_files(tmpdir)
    out_path = str(tmpdir / 'sparse.tif')
    with self._exceptions_enabled():
      with self.driver.Create(out_path, 500, 500):
        pass
      f = gdal.VSIFOpenL(out_path, 'rb')
      self.assertIsNotNone(f)
      try:
        status = gdal.VSIFGetRangeStatusL(f, 500 * 500, 1)
      finally:
        gdal.VSIFCloseL(f)
      self.assertNotEqual(status, gdal.VSI_RANGE_STATUS_DATA)

  # Upstream: test_tiff_write_154
  def test_empty_block_skipping_and_sparse_ok_createcopy(self) -> None:
    vsi_dir = self._vsimem_dir('write_154')
    path = f'{vsi_dir}/sparse.tif'
    with self._exceptions_enabled():
      with gdal.GetDriverByName('MEM').Create('', 500, 500) as src_ds:
        with self.driver.CreateCopy(
            path, src_ds, options=['BLOCKYSIZE=256']
        ) as ds:
          ds.FlushCache()
          self.assertEqual(gdal.VSIStatL(path).size, 162)
        self.assertEqual(gdal.VSIStatL(path).size, 256162)

        with self.driver.CreateCopy(
            path, src_ds, options=['BLOCKYSIZE=256', 'COMPRESS=DEFLATE']
        ) as ds:
          ds.FlushCache()
          self.assertIn(gdal.VSIStatL(path).size, (461, 462))
        self.assertIn(gdal.VSIStatL(path).size, (461, 462))

        with self.driver.CreateCopy(
            path, src_ds, options=['SPARSE_OK=YES', 'BLOCKYSIZE=256']
        ):
          pass
        self.assertEqual(gdal.VSIStatL(path).size, 162)

        with gdal.OpenEx(
            path, gdal.OF_UPDATE, open_options=['SPARSE_OK=YES']
        ) as ds:
          ds.GetRasterBand(1).Fill(0)
        self.assertEqual(gdal.VSIStatL(path).size, 162)

        with gdal.OpenEx(path, gdal.OF_UPDATE) as ds:
          ds.GetRasterBand(1).Fill(0)
        self.assertEqual(gdal.VSIStatL(path).size, 250162)

        with self.driver.CreateCopy(
            path,
            src_ds,
            options=['SPARSE_OK=YES', 'BLOCKYSIZE=256', 'COMPRESS=DEFLATE'],
        ):
          pass
        self.assertEqual(gdal.VSIStatL(path).size, 174)

        with self.driver.CreateCopy(
            path, src_ds, options=['SPARSE_OK=YES', 'TILED=YES']
        ):
          pass
        self.assertEqual(gdal.VSIStatL(path).size, 190)

      dt_cases = (
          ('signedbyte', gdal.GDT_Byte, ['PIXELTYPE=SIGNEDBYTE']),
          (gdal.GDT_Int16, gdal.GDT_Int16, []),
          (gdal.GDT_UInt16, gdal.GDT_UInt16, []),
          (gdal.GDT_Int32, gdal.GDT_Int32, []),
          (gdal.GDT_UInt32, gdal.GDT_UInt32, []),
          (gdal.GDT_Float32, gdal.GDT_Float32, []),
          (gdal.GDT_Float64, gdal.GDT_Float64, []),
      )
      for label, dt, extra in dt_cases:
        with gdal.GetDriverByName('MEM').Create('', 500, 500, 1, dt) as src_ds:
          with (
              gdal.quiet_errors(),
              self.driver.CreateCopy(
                  path,
                  src_ds,
                  options=['SPARSE_OK=YES', 'BLOCKYSIZE=256', *extra],
              ),
          ):
            pass
          self.assertEqual(gdal.VSIStatL(path).size, 162, label)

          src_ds.GetRasterBand(1).Fill(1)
          src_ds.GetRasterBand(1).SetNoDataValue(1)
          with (
              gdal.quiet_errors(),
              self.driver.CreateCopy(
                  path,
                  src_ds,
                  options=['SPARSE_OK=YES', 'BLOCKYSIZE=256', *extra],
              ),
          ):
            pass
          self.assertEqual(gdal.VSIStatL(path).size, 174, label)

      with gdal.GetDriverByName('MEM').Create('', 100, 1, 1) as src_ds:
        src_ds.GetRasterBand(1).Fill(0)
        src_ds.GetRasterBand(1).WriteRaster(99, 0, 1, 1, struct.pack('B', 1))
        with self.driver.CreateCopy(path, src_ds, options=['SPARSE_OK=YES']):
          pass
      self.assertEqual(gdal.VSIStatL(path).size, 246)

      with self.driver.Create(path, 1, 100, 1) as ds:
        ds.GetRasterBand(1).SetNoDataValue(1)
      with gdal.Open(path) as ds:
        offset = ds.GetRasterBand(1).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
      self.assertIsNotNone(offset)
      self.assertGreater(int(offset), 0)

  # Upstream: test_tiff_write_155
  def test_band_description_internal_and_pam(self) -> None:
    vsi_dir = self._vsimem_dir('write_155')
    path = f'{vsi_dir}/desc.tif'
    geotiff_path = f'{vsi_dir}/geotiff.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with self.driver.Create(path, 1, 1) as ds:
        ds.GetRasterBand(1).SetDescription('foo')
      self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetDescription(), 'foo')

      with gdal.Open(path) as ds:
        ds.GetRasterBand(1).SetDescription('bar')
      self.assertIsNotNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetDescription(), 'bar')

      self.driver.Delete(path)
      self.assertIsNone(gdal.VSIStatL(f'{path}.aux.xml'))

      with self.driver.Create(
          geotiff_path, 1, 1, options=['PROFILE=GeoTIFF']
      ) as ds:
        ds.GetRasterBand(1).SetDescription('foo')
      self.assertIsNotNone(gdal.VSIStatL(f'{geotiff_path}.aux.xml'))
      with gdal.Open(geotiff_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetDescription(), 'foo')

  # Upstream: test_tiff_write_156
  def test_get_data_coverage_status(self) -> None:
    vsi_dir = self._vsimem_dir('write_156')
    path = f'{vsi_dir}/cov.tif'
    strip_path = f'{vsi_dir}/cov_strip.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          64,
          64,
          options=[
              'SPARSE_OK=YES',
              'TILED=YES',
              'BLOCKXSIZE=32',
              'BLOCKYSIZE=32',
          ],
      ) as ds:
        band = ds.GetRasterBand(1)
        band.WriteRaster(0, 0, 1, 1, b'X')
        self.assertEqual(
            band.GetDataCoverageStatus(0, 0, 32, 32),
            [gdal.GDAL_DATA_COVERAGE_STATUS_DATA, 100.0],
        )
        self.assertEqual(
            band.GetDataCoverageStatus(32, 0, 32, 32),
            [gdal.GDAL_DATA_COVERAGE_STATUS_EMPTY, 0.0],
        )
        self.assertEqual(
            band.GetDataCoverageStatus(16, 16, 32, 32),
            [
                gdal.GDAL_DATA_COVERAGE_STATUS_DATA
                | gdal.GDAL_DATA_COVERAGE_STATUS_EMPTY,
                25.0,
            ],
        )

      with self.driver.Create(
          strip_path, 1, 512, options=['SPARSE_OK=YES', 'BLOCKYSIZE=1']
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 100, 1, 1, b'X')
      with gdal.Open(strip_path) as ds:
        flags, _ = ds.GetRasterBand(1).GetDataCoverageStatus(0, 100, 1, 1)
        self.assertEqual(flags, gdal.GDAL_DATA_COVERAGE_STATUS_DATA)

  # Upstream: test_tiff_write_157
  def test_float16_read_write_and_conversions(self) -> None:
    vsi_dir = self._vsimem_dir('write_157')
    path = f'{vsi_dir}/f16.tif'
    dst_path = f'{vsi_dir}/f16_dst.tif'
    vals = struct.pack(
        'H' * 14,
        0x0000,
        0x8000,
        0x7C00,
        0xFC00,
        0x7E00,
        0xFE00,
        0x3D00,
        0xBD00,
        0x0001,
        0x8001,
        0x03FF,
        0x83FF,
        0x0400,
        0x8400,
    )
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 14, 1, 1, gdal.GDT_Float32, options=['NBITS=16']
      ):
        pass
      with gdal.Open(path) as ds:
        offset = int(
            ds.GetRasterBand(1).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
        )
      with gdal.VSIFile(path, 'rb+') as f:
        f.seek(offset)
        f.write(vals)

      with gdal.Open(path) as ds:
        got = struct.unpack('e' * 14, ds.ReadRaster())
        expected = (
            0.0,
            -0.0,
            math.inf,
            -math.inf,
            math.nan,
            math.nan,
            1.25,
            -1.25,
            5.9604644775390625e-08,
            -5.9604644775390625e-08,
            6.0975551605224609e-05,
            -6.0975551605224609e-05,
            6.103515625e-05,
            -6.103515625e-05,
        )
        for i in range(14):
          if i in (4, 5):
            self.assertTrue(math.isnan(got[i]))
          else:
            self.assertEqual(got[i], expected[i])
        with gdal.Translate(dst_path, ds):
          pass

      with gdal.Open(dst_path) as ds:
        offset2 = int(
            ds.GetRasterBand(1).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
        )
      with gdal.VSIFile(dst_path, 'rb') as f:
        f.seek(offset2)
        self.assertEqual(f.read(14 * 2), vals)

      f32_path = f'{vsi_dir}/f32_to_f16.tif'
      f32_vals = struct.pack(
          'I' * 18,
          0x00000000,
          0x80000000,
          0x7F800000,
          0xFF800000,
          0x7FC00000,
          0xFFC00000,
          0x7F800001,
          0xFF800001,
          0x3FA00000,
          0xBFA00000,
          0x00000001,
          0x80000001,
          0x007FFFFF,
          0x807FFFFF,
          0x00800000,
          0x80800000,
          0x33800000,
          0x47800000,
      )
      with self.driver.Create(
          f32_path, 18, 1, 1, gdal.GDT_Float32, options=['NBITS=16']
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(
            0, 0, 18, 1, f32_vals, buf_type=gdal.GDT_Float32
        )
        with gdal.quiet_errors():
          ds.FlushCache()
      with gdal.Open(f32_path) as ds:
        got32 = struct.unpack('e' * 18, ds.ReadRaster())
      expected32 = (
          0.0,
          -0.0,
          math.inf,
          -math.inf,
          math.nan,
          math.nan,
          math.nan,
          math.nan,
          1.25,
          -1.25,
          0.0,
          -0.0,
          0.0,
          -0.0,
          0.0,
          -0.0,
          5.9604644775390625e-08,
          math.inf,
      )
      for i in range(18):
        if i in (4, 5, 6, 7):
          self.assertTrue(math.isnan(got32[i]))
        else:
          self.assertEqual(got32[i], expected32[i])

      px_path = f'{vsi_dir}/f16_px.tif'
      with gdal.Translate(
          px_path,
          gcore_util.GetTestFilePath('small_world.tif'),
          options='-co NBITS=16 -ot Float32',
      ):
        pass
      with gdal.Open(px_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 30111)
        self.assertEqual(ds.GetRasterBand(2).Checksum(), 32302)

  # Upstream: test_tiff_write_158
  def test_get_actual_block_size(self) -> None:
    vsi_dir = self._vsimem_dir('write_158')
    path = f'{vsi_dir}/blocks.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          20,
          40,
          1,
          options=['TILED=YES', 'BLOCKXSIZE=16', 'BLOCKYSIZE=32'],
      ) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(band.GetActualBlockSize(0, 0), (16, 32))
        self.assertEqual(band.GetActualBlockSize(1, 1), (4, 8))
        for bad_x, bad_y in ((2, 0), (0, 2), (-1, 0), (0, -1)):
          self.assertIsNone(band.GetActualBlockSize(bad_x, bad_y))

  # Upstream: test_tiff_write_159
  def test_copy_src_overviews_jpeg_cog_and_tablesmode(self) -> None:
    vsi_dir = self._vsimem_dir('write_159')
    out_path = f'{vsi_dir}/cog_jpeg.tif'
    prev_table = ''
    with self._exceptions_enabled():
      with gdal.Translate(
          '', gcore_util.GetTestFilePath('small_world.tif'), format='MEM'
      ) as src_ds:
        src_ds.BuildOverviews('NEAR', overviewlist=[2, 4])
        for opts in ([], ['JPEG_QUALITY=50'], ['PHOTOMETRIC=YCBCR']):
          with self.driver.CreateCopy(
              out_path,
              src_ds,
              options=['COPY_SRC_OVERVIEWS=YES', 'COMPRESS=JPEG', *opts],
          ):
            pass
          with gdal.Open(out_path) as ds:
            band = ds.GetRasterBand(1)
            self.assertNotEqual(band.Checksum(), 0)
            self.assertNotEqual(band.GetOverview(0).Checksum(), 0)
            self.assertNotEqual(band.GetOverview(1).Checksum(), 0)
            ifd_main = int(band.GetMetadataItem('IFD_OFFSET', 'TIFF'))
            ifd_0 = int(
                band.GetOverview(0).GetMetadataItem('IFD_OFFSET', 'TIFF')
            )
            ifd_1 = int(
                band.GetOverview(1).GetMetadataItem('IFD_OFFSET', 'TIFF')
            )
            d_1 = int(
                band.GetOverview(1).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
            )
            d_0 = int(
                band.GetOverview(0).GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF')
            )
            d_m = int(band.GetMetadataItem('BLOCK_OFFSET_0_0', 'TIFF'))
            self.assertLess(ifd_main, ifd_0)
            self.assertLess(ifd_0, ifd_1)
            self.assertLess(ifd_1, d_1)
            self.assertLess(d_1, d_0)
            self.assertLess(d_0, d_m)
            t_main = band.GetMetadataItem('JPEGTABLES', 'TIFF')
            t_0 = band.GetOverview(0).GetMetadataItem('JPEGTABLES', 'TIFF')
            t_1 = band.GetOverview(1).GetMetadataItem('JPEGTABLES', 'TIFF')
            self.assertEqual(t_main, t_0)
            self.assertEqual(t_0, t_1)
            self.assertNotEqual(t_main, prev_table)
            prev_table = t_main

      with gdal.Translate(
          '', gcore_util.GetTestFilePath('byte.tif'), format='MEM'
      ) as src_ds:
        src_ds.BuildOverviews('NEAR', overviewlist=[2])
        for mode in range(4):
          with self.driver.CreateCopy(
              out_path,
              src_ds,
              options=[
                  'COPY_SRC_OVERVIEWS=YES',
                  'COMPRESS=JPEG',
                  f'JPEGTABLESMODE={mode}',
              ],
          ):
            pass
          with gdal.Open(out_path) as ds:
            self.assertEqual(ds.GetRasterBand(1).Checksum(), 4743)
            self.assertEqual(
                ds.GetRasterBand(1).GetOverview(0).Checksum(), 1133
            )

  # Upstream: test_tiff_write_160
  def test_create_blockysize_greater_than_height(self) -> None:
    vsi_dir = self._vsimem_dir('write_160')
    path = f'{vsi_dir}/tall_strip.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 10, 10, options=['BLOCKYSIZE=11']) as ds:
        ds.GetRasterBand(1).Fill(255)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 1218)

  # Upstream: test_tiff_write_161
  def test_set_gcps_clears_geotransform_and_vice_versa(self) -> None:
    vsi_dir = self._vsimem_dir('write_161')
    path = f'{vsi_dir}/gt_gcp.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetGeoTransform([0, 1, 2, 3, 4, 5])
      with (
          gdal.Open(path, gdal.GA_Update) as ds,
          gdal.Open(gcore_util.GetTestFilePath('gcps.vrt')) as gcp_src,
          gdal.quiet_errors(),
      ):
        self.assertEqual(ds.SetGCPs(gcp_src.GetGCPs(), ''), 0)
        self.assertIsNone(ds.GetGeoTransform(can_return_null=True))
      with gdal.Open(path, gdal.GA_Update) as ds:
        self.assertTrue(ds.GetGCPs())
        self.assertIsNone(ds.GetGeoTransform(can_return_null=True))
        with gdal.quiet_errors():
          self.assertEqual(ds.SetGeoTransform([0, 1, 2, 3, 4, 5]), 0)
        self.assertEqual(ds.GetGeoTransform(), (0.0, 1.0, 2.0, 3.0, 4.0, 5.0))
        self.assertFalse(ds.GetGCPs())
      with gdal.Open(path) as ds:
        self.assertFalse(ds.GetGCPs())
        self.assertEqual(ds.GetGeoTransform(), (0.0, 1.0, 2.0, 3.0, 4.0, 5.0))

  # Upstream: test_tiff_write_162
  def test_jpeg_compressed_512x512_tiles(self) -> None:
    vsi_dir = self._vsimem_dir('write_162')
    out_path = f'{vsi_dir}/bigtile.tif'
    with (
        self._exceptions_enabled(),
        self._capture_errors() as errors,
        gdal.GetDriverByName('MEM').Create('', 512, 512, 3) as src_ds,
        self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                'TILED=YES',
                'BLOCKXSIZE=512',
                'BLOCKYSIZE=512',
                'COMPRESS=JPEG',
            ],
        ),
    ):
      pass
    self.assertEmpty(errors)

  # Upstream: test_tiff_write_163
  def test_strip_chopping_blockysize_20000(self) -> None:
    vsi_dir = self._vsimem_dir('write_163')
    out_path = f'{vsi_dir}/chopping.tif'
    with self._exceptions_enabled():
      with gdal.Translate(
          out_path,
          gcore_util.GetTestFilePath('byte.tif'),
          options='-outsize 1 20000 -co BLOCKYSIZE=20000 -co PROFILE=BASELINE',
      ):
        pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 47600)
        self.assertEqual(
            ds.GetRasterBand(1).GetMetadataItem('BLOCK_OFFSET_0_2', 'TIFF'),
            str(146 + 2 * 8192),
        )

  # Upstream: test_tiff_write_164
  def test_geotransform_y_sign_0_1_0_0_0_pm1(self) -> None:
    vsi_dir = self._vsimem_dir('write_164')
    path = f'{vsi_dir}/gt.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetGeoTransform([0, 1, 0, 0, 0, 1])
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetGeoTransform(can_return_null=True), (0, 1, 0, 0, 0, 1)
        )
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetGeoTransform([0, 1, 0, 0, 0, -1])
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetGeoTransform(can_return_null=True), (0, 1, 0, 0, 0, -1)
        )

  # Upstream: test_tiff_write_165
  def test_per_band_nodata_emits_warning_and_uses_last_value(self) -> None:
    vsi_dir = self._vsimem_dir('write_165')
    path = f'{vsi_dir}/nd.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1, 3) as ds:
        self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(100), 0)
        with self._capture_errors() as errors:
          self.assertEqual(ds.GetRasterBand(2).SetNoDataValue(200), 0)
        self.assertTrue(
            any(err_cls == gdal.CE_Warning for err_cls, _, _ in errors), errors
        )
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 100)
        self.assertEqual(ds.GetRasterBand(2).GetNoDataValue(), 200)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 200)

  # Upstream: test_tiff_write_166
  def test_vertcs_scale_and_offset(self) -> None:
    vsi_dir = self._vsimem_dir('write_166')
    src_path = f'{vsi_dir}/byte.tif'
    out_path = f'{vsi_dir}/out.tif'
    gdal.FileFromMemBuffer(
        src_path,
        pathlib.Path(gcore_util.GetTestFilePath('byte.tif')).read_bytes(),
    )
    with self._exceptions_enabled():
      with (
          gdal.config_option('GTIFF_REPORT_COMPD_CS', 'YES'),
          gdal.Open(
              gcore_util.GetTestFilePath('tiff_vertcs_scale_offset.tif')
          ) as ds,
      ):
        self.assertEqual(ds.GetRasterBand(1).GetScale(), 2.0)
        self.assertEqual(ds.GetRasterBand(1).GetOffset(), 10.0)

      for extra_opts, exp_scale, exp_offset in (
          ('-a_scale 2.0 -a_offset 10', 2.0, 10.0),
          ('-a_offset 10', 1.0, 10.0),
      ):
        with gdal.Translate(
            out_path,
            src_path,
            options=f'-a_srs EPSG:26711+5773 {extra_opts} -co PROFILE=GEOTIFF',
        ):
          pass
        self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
        with (
            gdal.config_option('GTIFF_REPORT_COMPD_CS', 'YES'),
            gdal.Open(out_path) as ds,
        ):
          self.assertEqual(ds.GetRasterBand(1).GetScale(), exp_scale)
          self.assertEqual(ds.GetRasterBand(1).GetOffset(), exp_offset)

      sr = osr.SpatialReference()
      sr.SetFromUserInput('EPSG:26711+5773')
      sr_wkt = sr.ExportToWkt()
      for set_scale, set_offset, exp_scale, exp_offset in (
          (2.0, 10.0, 2.0, 10.0),
          (2.0, None, 2.0, 0.0),
          (None, 10.0, 1.0, 10.0),
      ):
        with self.driver.Create(
            out_path, 1, 1, options=['PROFILE=GEOTIFF']
        ) as ds:
          ds.SetProjection(sr_wkt)
          ds.SetGeoTransform([440720, 60, 0, 3751320, 0, -60])
          if set_scale is not None:
            ds.GetRasterBand(1).SetScale(set_scale)
          if set_offset is not None:
            ds.GetRasterBand(1).SetOffset(set_offset)
        self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
        with (
            gdal.config_option('GTIFF_REPORT_COMPD_CS', 'YES'),
            gdal.Open(out_path) as ds,
        ):
          self.assertEqual(ds.GetRasterBand(1).GetScale(), exp_scale)
          self.assertEqual(ds.GetRasterBand(1).GetOffset(), exp_offset)

  # Upstream: test_tiff_write_167_deflate_zlevel
  def test_deflate_zlevel_reduces_size_in_create_and_createcopy(self) -> None:
    vsi_dir = self._vsimem_dir('write_167')
    out_path = f'{vsi_dir}/deflate.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('small_world.tif')) as src_ds:
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=DEFLATE', 'ZLEVEL=1']
        ):
          pass
        size_z1 = gdal.VSIStatL(out_path).size

        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=self._tsan_safe_options(
                ['COMPRESS=DEFLATE', 'NUM_THREADS=2', 'ZLEVEL=9']
            ),
        ):
          pass
        size_z9 = gdal.VSIStatL(out_path).size
        # third_party/rust/zlib_rs randomizes levels 1..9 under debug_assertions
        # to a process-wide RANDOM_LEVEL, so sizes are equal in fastbuild.
        self.assertLessEqual(size_z9, size_z1)

        with self.driver.Create(
            out_path,
            src_ds.RasterXSize,
            src_ds.RasterYSize,
            src_ds.RasterCount,
            options=['COMPRESS=DEFLATE', 'ZLEVEL=9'],
        ) as ds:
          ds.SetProjection(src_ds.GetProjectionRef())
          ds.SetGeoTransform(src_ds.GetGeoTransform())
          ds.WriteRaster(
              0, 0, src_ds.RasterXSize, src_ds.RasterYSize, src_ds.ReadRaster()
          )
        self.assertEqual(gdal.VSIStatL(out_path).size, size_z9)

  # Upstream: test_tiff_write_168_ccitfax3, test_tiff_write_169_ccitrle
  @parameterized.named_parameters(
      ('ccittfax3', 'CCITTFAX3'),
      ('ccitrle', 'CCITTRLE'),
  )
  def test_ccitt_monobit_compressions(self, compression: str) -> None:
    vsi_dir = self._vsimem_dir(f'ccitt_{compression}')
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('oddsize1bit.tif')) as src_ds:
        expected_arr = src_ds.ReadAsArray()
        with self.driver.CreateCopy(
            out_path, src_ds, options=['NBITS=1', f'COMPRESS={compression}']
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 5918)
        np.testing.assert_array_equal(ds.ReadAsArray(), expected_arr)

  # Upstream: test_tiff_write_170_invalid_compresion
  def test_invalid_compression_option_emits_warning_or_error(self) -> None:
    vsi_dir = self._vsimem_dir('write_170')
    out_path = f'{vsi_dir}/out.tif'
    with (
        self._exceptions_enabled(),
        self._capture_errors() as errors,
        gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds,
    ):
      try:
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=INVALID']
        ):
          pass
      except RuntimeError as exc:
        errors.append((gdal.CE_Failure, 0, str(exc)))
    self.assertTrue(
        any(
            err_cls == gdal.CE_Warning
            and 'COMPRESS=INVALID value not recognised' in msg
            for err_cls, _, msg in errors
        ),
        errors,
    )

  # Upstream: test_tiff_write_171_zstd, test_tiff_write_171_zstd_predictor
  @parameterized.named_parameters(
      ('plain', ['COMPRESS=ZSTD', 'ZSTD_LEVEL=1']),
      ('predictor_2', ['COMPRESS=ZSTD', 'ZSTD_LEVEL=1', 'PREDICTOR=2']),
  )
  def test_zstd_compression(self, options: list[str]) -> None:
    vsi_dir = self._vsimem_dir(f'zstd_{len(options)}')
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        expected_arr = src_ds.ReadAsArray()
        with self.driver.CreateCopy(out_path, src_ds, options=options):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
        np.testing.assert_array_equal(ds.ReadAsArray(), expected_arr)

  # Upstream: test_tiff_write_webp
  @parameterized.named_parameters(
      ('write_image_structure_yes', True),
      ('write_image_structure_no', False),
  )
  def test_webp_compression(self, write_image_structure: bool) -> None:
    vsi_dir = self._vsimem_dir(f'webp_{write_image_structure}')
    out_path = f'{vsi_dir}/webp.tif'
    with self._exceptions_enabled():
      with (
          gdal.Open(gcore_util.GetTestFilePath('rgbsmall.tif')) as src_ds,
          gdal.config_option(
              'GTIFF_WRITE_IMAGE_STRUCTURE_METADATA',
              'YES' if write_image_structure else 'NO',
          ),
      ):
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=WEBP', 'WEBP_LEVEL=50']
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetMetadataItem('WEBP_LOSSLESS', '_DEBUG_'), '0')
        if write_image_structure:
          self.assertEqual(ds.GetMetadataItem('WEBP_LEVEL', '_DEBUG_'), '50')
          self.assertEqual(
              ds.GetMetadataItem('WEBP_LEVEL', 'IMAGE_STRUCTURE'), '50'
          )
        else:
          self.assertEqual(ds.GetMetadataItem('WEBP_LEVEL', '_DEBUG_'), '75')
        self.assertEqual(
            ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            'LOSSY',
        )
        cs = [ds.GetRasterBand(i + 1).Checksum() for i in range(3)]
        self.assertNotEqual(cs, [0, 0, 0])

  # Upstream: test_tiff_write_tiled_webp
  @parameterized.named_parameters(
      ('write_image_structure_yes', True),
      ('write_image_structure_no', False),
  )
  def test_tiled_lossless_webp(self, write_image_structure: bool) -> None:
    vsi_dir = self._vsimem_dir(f'tiled_webp_{write_image_structure}')
    out_path = f'{vsi_dir}/webp_lossless.tif'
    with self._exceptions_enabled():
      with (
          gdal.Open(gcore_util.GetTestFilePath('rgbsmall.tif')) as src_ds,
          gdal.config_option(
              'GTIFF_WRITE_IMAGE_STRUCTURE_METADATA',
              'YES' if write_image_structure else 'NO',
          ),
      ):
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=['COMPRESS=WEBP', 'WEBP_LOSSLESS=true', 'TILED=true'],
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('WEBP_LOSSLESS', '_DEBUG_'),
            '1' if write_image_structure else '0',
        )
        self.assertEqual(
            ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            'LOSSLESS',
        )
        self.assertIsNone(ds.GetMetadataItem('WEBP_LEVEL', 'IMAGE_STRUCTURE'))
        self.assertEqual(
            [ds.GetRasterBand(i + 1).Checksum() for i in range(3)],
            [21212, 21053, 21349],
        )
      with gdal.Open(out_path, gdal.GA_Update) as ds:
        self.assertEqual(ds.GetMetadataItem('WEBP_LOSSLESS', '_DEBUG_'), '1')
        self.assertEqual(
            ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            'LOSSLESS',
        )

  # Upstream: test_tiff_write_webp_huge_single_strip
  def test_webp_huge_single_strip(self) -> None:
    vsi_dir = self._vsimem_dir('webp_huge_strip')
    out_path = f'{vsi_dir}/huge_webp.tif'
    src_path = gcore_util.GetTestFilePath('tif_webp_huge_single_strip.tif')
    with self._exceptions_enabled():
      with gdal.Open(src_path) as src_ds:
        orig_stats = [
            src_ds.GetRasterBand(i + 1).ComputeStatistics(True)
            for i in range(3)
        ]
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=WEBP', 'BLOCKYSIZE=2001']
        ):
          pass
      with gdal.Open(out_path) as ds:
        got_stats = [
            ds.GetRasterBand(i + 1).ComputeStatistics(True) for i in range(3)
        ]
    for i in range(3):
      for j in range(4):
        self.assertAlmostEqual(
            got_stats[i][j],
            orig_stats[i][j],
            delta=max(1e-6, 0.1 * abs(orig_stats[i][j])),
        )

  # Upstream: test_tiff_write_172_geometadata_tiff_rsid
  def test_geometadata_and_tiff_rsid_tags(self) -> None:
    vsi_dir = self._vsimem_dir('write_172')
    path = f'{vsi_dir}/dgiwg.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetMetadataItem('GEO_METADATA', 'foo')
        ds.SetMetadataItem('TIFF_RSID', 'bar')
      with gdal.Open(path, gdal.GA_Update) as ds:
        self.assertEqual(ds.GetMetadataItem('GEO_METADATA'), 'foo')
        self.assertEqual(ds.GetMetadataItem('TIFF_RSID'), 'bar')
        ds.SetMetadata({})
      with gdal.Open(path) as ds:
        self.assertIsNone(ds.GetMetadataItem('GEO_METADATA'))
        self.assertIsNone(ds.GetMetadataItem('TIFF_RSID'))

  # Upstream: test_tiff_write_173..176
  @parameterized.named_parameters(
      ('lerc', ['COMPRESS=LERC'], 4672),
      ('lerc_deflate', ['COMPRESS=LERC_DEFLATE'], 4672),
      ('lerc_deflate_zlevel1', ['COMPRESS=LERC_DEFLATE', 'ZLEVEL=1'], 4672),
      ('lerc_zstd', ['COMPRESS=LERC_ZSTD'], 4672),
      ('lerc_zstd_level1', ['COMPRESS=LERC_ZSTD', 'ZSTD_LEVEL=1'], 4672),
      ('lerc_max_z_error1', ['COMPRESS=LERC', 'MAX_Z_ERROR=1'], 4529),
  )
  def test_lerc_compressions(
      self, options: list[str], expected_cs: int
  ) -> None:
    vsi_dir = self._vsimem_dir(self.id().rsplit('.', 1)[-1])
    out_path = f'{vsi_dir}/lerc.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
        with self.driver.CreateCopy(out_path, src_ds, options=options):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)

  # Upstream: test_tiff_write_177_lerc_several_bands_tiling, 180_lerc_separate
  @parameterized.named_parameters(
      ('tiled', ['COMPRESS=LERC', 'TILED=YES']),
      ('separate', ['COMPRESS=LERC', 'INTERLEAVE=BAND']),
  )
  def test_lerc_multiband(self, options: list[str]) -> None:
    vsi_dir = self._vsimem_dir(f'lerc_mb_{options[1]}')
    out_path = f'{vsi_dir}/lerc.tif'
    with self._exceptions_enabled():
      with gdal.Translate(
          out_path,
          gcore_util.GetTestFilePath('small_world.tif'),
          creationOptions=options,
      ):
        pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            [ds.GetRasterBand(i + 1).Checksum() for i in range(3)],
            [30111, 32302, 40026],
        )

  # Upstream: test_tiff_write_178_lerc_with_alpha
  def test_lerc_with_alpha(self) -> None:
    vsi_dir = self._vsimem_dir('write_178')
    out_path = f'{vsi_dir}/rgba_lerc.tif'
    with self._exceptions_enabled():
      with gdal.Translate(
          out_path,
          gcore_util.GetTestFilePath('stefan_full_rgba.tif'),
          creationOptions=['COMPRESS=LERC'],
      ):
        pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            [ds.GetRasterBand(i + 1).Checksum() for i in range(4)],
            [12603, 58561, 36064, 10807],
        )

  # Upstream: test_tiff_write_178_lerc_with_alpha_0_and_255
  def test_lerc_with_alpha_0_and_255(self) -> None:
    vsi_dir = self._vsimem_dir('write_178_alpha0_255')
    src_path = f'{vsi_dir}/src.tif'
    out_path = f'{vsi_dir}/dst.tif'
    arr = np.array([[255, 255], [255, 0]], dtype=np.uint8)
    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.ImportFromEPSG(26711)
      with self.driver.Create(
          src_path, 2, 2, 4, gdal.GDT_Byte, options=['ALPHA=YES']
      ) as src_ds:
        src_ds.SetProjection(srs.ExportToWkt())
        src_ds.SetGeoTransform([440720, 60, 0, 3750240, 0, -60])
        for i in range(4):
          src_ds.GetRasterBand(i + 1).WriteArray(arr)
      with gdal.Translate(
          out_path, src_path, creationOptions=['COMPRESS=LERC']
      ):
        pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            [ds.GetRasterBand(i + 1).Checksum() for i in range(4)],
            [13, 13, 13, 13],
        )

  # Upstream: test_tiff_write_179_lerc_data_types
  def test_lerc_data_types(self) -> None:
    vsi_dir = self._vsimem_dir('write_179')
    out_path = f'{vsi_dir}/lerc.tif'
    sb_path = f'{vsi_dir}/signedbyte.tif'
    with self._exceptions_enabled():
      for src_name in (
          'uint16.tif',
          'int16.tif',
          'uint32.tif',
          'int32.tif',
          'float32.tif',
          'float64.tif',
      ):
        with gdal.Translate(
            out_path,
            gcore_util.GetTestFilePath(src_name),
            creationOptions=['COMPRESS=LERC'],
        ):
          pass
        with gdal.Open(out_path) as ds:
          self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672, src_name)

      with gdal.quiet_errors():
        with gdal.Translate(
            sb_path,
            gcore_util.GetTestFilePath('byte.tif'),
            creationOptions=['PIXELTYPE=SIGNEDBYTE'],
        ):
          pass
      with gdal.Translate(out_path, sb_path, creationOptions=['COMPRESS=LERC']):
        pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 1046)

      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'Unsupported combination of SampleFormat'
          ),
      ):
        with gdal.Translate(
            out_path,
            gcore_util.GetTestFilePath('cfloat32.tif'),
            creationOptions=['COMPRESS=LERC'],
        ):
          pass

  # Upstream: test_tiff_write_lerc_overview
  @parameterized.named_parameters(
      ('ext_zstd', True, 'LERC_ZSTD'),
      ('int_zstd', False, 'LERC_ZSTD'),
      ('ext_deflate', True, 'LERC_DEFLATE'),
      ('int_deflate', False, 'LERC_DEFLATE'),
  )
  def test_lerc_overview_max_z_error(
      self, external_ovr: bool, compression: str
  ) -> None:
    vsi_dir = self._vsimem_dir(f'lerc_ovr_{external_ovr}_{compression}')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    checksums: list[tuple[int, int, int]] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 256, 256)
      for idx, z_error in enumerate((0, 10, 10)):
        fname = f'{vsi_dir}/case_{idx}.tif'
        with contextlib.ExitStack() as stack:
          ds = stack.enter_context(
              self.driver.Create(
                  fname,
                  256,
                  256,
                  1,
                  options=[f'COMPRESS={compression}', f'MAX_Z_ERROR={z_error}'],
              )
          )
          ds.GetRasterBand(1).WriteRaster(0, 0, 256, 256, data)
          ovr_err = 30 if idx == 2 else z_error
          opts = {'MAX_Z_ERROR_OVERVIEW': str(ovr_err)}
          if external_ovr:
            stack.close()
            ds = stack.enter_context(gdal.Open(fname))
            opts['COMPRESS_OVERVIEW'] = compression
          with gdal.config_options(opts):
            ds.BuildOverviews('AVERAGE', overviewlist=[2, 4])
        with gdal.Open(fname) as ds:
          band = ds.GetRasterBand(1)
          self.assertEqual(
              band.GetOverview(0)
              .GetDataset()
              .GetMetadataItem('COMPRESSION', 'IMAGE_STRUCTURE'),
              compression,
          )
          checksums.append((
              band.Checksum(),
              band.GetOverview(0).Checksum(),
              band.GetOverview(1).Checksum(),
          ))

    for level in range(3):
      self.assertNotEqual(checksums[0][level], checksums[1][level])
      self.assertNotEqual(checksums[0][level], checksums[2][level])
    self.assertEqual(checksums[1][0], checksums[2][0])
    self.assertNotEqual(checksums[1][1], checksums[2][1])
    self.assertNotEqual(checksums[1][2], checksums[2][2])

  # Upstream: test_tiff_write_lerc_max_z_error_overview
  @parameterized.named_parameters(
      ('zerr_0', 0),
      ('zerr_1_5', 1.5),
  )
  def test_lerc_max_z_error_overview_option(self, z_error: float) -> None:
    vsi_dir = self._vsimem_dir(f'lerc_maxz_{z_error}')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 256, 256)
      p1 = f'{vsi_dir}/ref.tif'
      opts1 = ['COMPRESS=LERC'] + (
          [f'MAX_Z_ERROR={z_error}'] if z_error else []
      )
      with self.driver.Create(p1, 256, 256, 1, options=opts1) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 256, 256, data)
        ds.BuildOverviews('AVERAGE', overviewlist=[2])
      with gdal.Open(p1) as ds:
        self.assertEqual(
            float(ds.GetMetadataItem('MAX_Z_ERROR', '_DEBUG_')), z_error
        )
        self.assertEqual(
            float(ds.GetMetadataItem('MAX_Z_ERROR_OVERVIEW', '_DEBUG_')),
            z_error,
        )
        self.assertEqual(
            float(
                ds.GetRasterBand(1)
                .GetOverview(0)
                .GetDataset()
                .GetMetadataItem('MAX_Z_ERROR', '_DEBUG_')
            ),
            z_error,
        )
        ref_main = ds.GetRasterBand(1).Checksum()
        ref_ovr = ds.GetRasterBand(1).GetOverview(0).Checksum()

      p2 = f'{vsi_dir}/ovr25.tif'
      opts2 = ['COMPRESS=LERC', 'MAX_Z_ERROR_OVERVIEW=2.5'] + (
          [f'MAX_Z_ERROR={z_error}'] if z_error else []
      )
      with self.driver.Create(p2, 256, 256, 1, options=opts2) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 256, 256, data)
        ds.BuildOverviews('AVERAGE', overviewlist=[2])
      with gdal.Open(p2) as ds:
        self.assertEqual(
            float(ds.GetMetadataItem('MAX_Z_ERROR', '_DEBUG_')), z_error
        )
        self.assertEqual(
            float(ds.GetMetadataItem('MAX_Z_ERROR_OVERVIEW', '_DEBUG_')), 2.5
        )
        self.assertEqual(
            float(
                ds.GetRasterBand(1)
                .GetOverview(0)
                .GetDataset()
                .GetMetadataItem('MAX_Z_ERROR', '_DEBUG_')
            ),
            2.5,
        )
        self.assertEqual(ds.GetRasterBand(1).Checksum(), ref_main)
        self.assertNotEqual(
            ds.GetRasterBand(1).GetOverview(0).Checksum(), ref_ovr
        )

  # Upstream: test_tiff_write_lerc_zlevel, test_tiff_write_lerc_zstd_level
  @parameterized.named_parameters(
      ('deflate_ext', 'LERC_DEFLATE', 'ZLEVEL_OVERVIEW', (1, 9), True),
      ('deflate_int', 'LERC_DEFLATE', 'ZLEVEL_OVERVIEW', (1, 9), False),
      ('zstd_ext', 'LERC_ZSTD', 'ZSTD_LEVEL_OVERVIEW', (1, 22), True),
      ('zstd_int', 'LERC_ZSTD', 'ZSTD_LEVEL_OVERVIEW', (1, 22), False),
  )
  def test_lerc_subcompressor_overview_levels(
      self,
      compression: str,
      opt_name: str,
      levels: tuple[int, int],
      external_ovr: bool,
  ) -> None:
    vsi_dir = self._vsimem_dir(f'lerc_lvl_{compression}_{external_ovr}')
    utm_path = gcore_util.GetTestFilePath('gtiff/utm.tif')
    sizes: list[int] = []
    with self._exceptions_enabled(), gdal.Open(utm_path) as src_ds:
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 256, 256)
      for level in levels:
        fname = f'{vsi_dir}/lvl_{level}.tif'
        with contextlib.ExitStack() as stack:
          ds = stack.enter_context(
              self.driver.Create(
                  fname, 256, 256, 1, options=[f'COMPRESS={compression}']
              )
          )
          ds.GetRasterBand(1).WriteRaster(0, 0, 256, 256, data)
          opts = {'MAX_Z_ERROR_OVERVIEW': '10', opt_name: str(level)}
          if external_ovr:
            stack.close()
            ds = stack.enter_context(gdal.Open(fname))
            opts['COMPRESS_OVERVIEW'] = compression
          with gdal.config_options(opts):
            ds.BuildOverviews('AVERAGE', overviewlist=[2, 4])
        stat_path = f'{fname}.ovr' if external_ovr else fname
        sizes.append(gdal.VSIStatL(stat_path).size)
    if compression == 'LERC_DEFLATE':
      # third_party/rust/zlib_rs randomizes levels 1..9 under debug_assertions.
      self.assertGreaterEqual(sizes[0], sizes[1])
    else:
      self.assertGreater(sizes[0], sizes[1])

  # Upstream: test_tiff_write_181_xmp, 181_xmp_copy, 182_xmp_delete
  def test_xmp_set_copy_and_delete(self) -> None:
    vsi_dir = self._vsimem_dir('xmp_suite')
    xmp_src = gcore_util.GetTestFilePath('byte_with_xmp.tif')
    created = f'{vsi_dir}/created.tif'
    copied = f'{vsi_dir}/copied.tif'
    deleted = f'{vsi_dir}/deleted.tif'

    with self._exceptions_enabled():
      with gdal.Open(xmp_src) as src_ds:
        xmp = src_ds.GetMetadata('xml:XMP')
        self.assertTrue(xmp and 'W5M0MpCehiHzreSzNTczkc9d' in xmp[0])
        with self.driver.Create(created, 1, 1) as ds:
          ds.SetMetadata(xmp, 'xml:XMP')
        with self.driver.CreateCopy(copied, src_ds):
          pass
      with gdal.Open(created) as ds:
        read_xmp = ds.GetMetadata('xml:XMP')
        self.assertTrue(read_xmp and 'W5M0MpCehiHzreSzNTczkc9d' in read_xmp[0])
      with gdal.Open(copied) as ds:
        self.assertEqual(
            int(ds.GetRasterBand(1).GetMetadataItem('IFD_OFFSET', 'TIFF')), 8
        )
        copy_xmp = ds.GetMetadata('xml:XMP')
        self.assertTrue(copy_xmp and 'W5M0MpCehiHzreSzNTczkc9d' in copy_xmp[0])

      gdal.FileFromMemBuffer(deleted, pathlib.Path(xmp_src).read_bytes())
      with gdal.Open(deleted, gdal.GA_Update) as ds:
        self.assertTrue(ds.GetMetadata('xml:XMP'))
        ds.SetMetadata(None, 'xml:XMP')
      with gdal.Open(deleted) as ds:
        self.assertFalse(ds.GetMetadata('xml:XMP'))

  # Upstream: test_tiff_write_183_createcopy_append_subdataset, 184
  def test_append_subdataset_create_and_createcopy(self) -> None:
    vsi_dir = self._vsimem_dir('append_subds')
    byte_path = gcore_util.GetTestFilePath('byte.tif')
    utm_path = gcore_util.GetTestFilePath('utmsmall.tif')
    with self._exceptions_enabled():
      p1 = f'{vsi_dir}/cc_append.tif'
      with gdal.Translate(p1, byte_path):
        pass
      with gdal.Translate(
          p1, utm_path, creationOptions=['APPEND_SUBDATASET=YES']
      ):
        pass
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      with gdal.Open(f'GTIFF_DIR:2:{p1}') as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 50054)

      p2 = f'{vsi_dir}/c_append.tif'
      with gdal.Translate(p2, byte_path):
        pass
      with self.driver.Create(
          p2, 1, 1, options=['APPEND_SUBDATASET=YES']
      ) as ds:
        ds.GetRasterBand(1).Fill(255)
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      with gdal.Open(f'GTIFF_DIR:2:{p2}') as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 3)

  # Upstream: test_tiff_write_185_lerc_create_and_overview
  def test_lerc_create_buildoverviews_and_copy(self) -> None:
    vsi_dir = self._vsimem_dir('write_185')
    p1 = f'{vsi_dir}/lerc1.tif'
    p2 = f'{vsi_dir}/lerc2.tif'
    with self._exceptions_enabled():
      with self._capture_errors() as errors:
        with gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds:
          with self.driver.Create(
              p1, 20, 20, options=['COMPRESS=LERC_DEFLATE']
          ) as ds:
            ds.WriteRaster(0, 0, 20, 20, src_ds.ReadRaster())
            ds.BuildOverviews('NEAR', [2])
        with gdal.Open(p1) as ds:
          self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
          self.assertEqual(ds.GetRasterBand(1).GetOverview(0).Checksum(), 1087)
          with self.driver.CreateCopy(
              p2,
              ds,
              options=['COMPRESS=LERC_DEFLATE', 'COPY_SRC_OVERVIEWS=YES'],
          ):
            pass
      self.assertEmpty(errors)
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
        self.assertEqual(ds.GetRasterBand(1).GetOverview(0).Checksum(), 1087)

  # Upstream: test_tiff_write_deflate_4GB
  def test_deflate_uncompressed_strip_over_4gb(self) -> None:
    if not self._check_libtiff_at_least(4, 0, 11):
      self.fail('Expected libtiff >= 4.0.11 in Google3')
    vsi_dir = self._vsimem_dir('deflate_4gb')
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with gdal.GetDriverByName('MEM').Create('', 20, 20) as ref_ds:
        ref_ds.GetRasterBand(1).Fill(127)
        expected = ref_ds.ReadRaster()
        with gdal.Translate(
            out_path,
            ref_ds,
            options=(
                '-co TILED=YES -co COMPRESS=DEFLATE '
                '-co BLOCKXSIZE=50000 -co BLOCKYSIZE=86000 '
                '-outsize 50000 86000'
            ),
        ):
          pass
      with gdal.Open(out_path) as ds:
        got = ds.ReadRaster(
            0, 0, ds.RasterXSize, ds.RasterYSize, buf_xsize=20, buf_ysize=20
        )
      self.assertEqual(got, expected)

  # Upstream: test_tiff_write_rewrite_lzw_strip
  def test_rewrite_lzw_strip_near_8kb(self) -> None:
    if not self._check_libtiff_at_least(4, 0, 11):
      self.fail('Expected libtiff >= 4.0.11 in Google3')
    vsi_dir = self._vsimem_dir('rewrite_lzw_strip')
    tmp_path = f'{vsi_dir}/lzw.tif'
    src_bytes = pathlib.Path(
        gcore_util.GetTestFilePath('bug_gh_1439_to_be_updated_lzw.tif')
    ).read_bytes()
    gdal.FileFromMemBuffer(tmp_path, src_bytes)
    with self._exceptions_enabled():
      with (
          gdal.Open(tmp_path, gdal.GA_Update) as ds,
          gdal.Open(
              gcore_util.GetTestFilePath('bug_gh_1439_update_lzw.tif')
          ) as upd_ds,
      ):
        ds.WriteRaster(0, 0, 4096, 1, upd_ds.ReadRaster())
      with self._capture_errors() as errors, gdal.Open(tmp_path) as ds:
        row = ds.GetRasterBand(1).ReadRaster(0, 1, 4096, 1)
      self.assertNotEmpty(row)
      self.assertEmpty(errors)

  # Upstream: test_tiff_write_overviews_mask_no_ovr_on_mask
  def test_overviews_with_mask_no_ovr_on_mask(self) -> None:
    vsi_dir = self._vsimem_dir('ovr_mask_no_ovr')
    p1 = f'{vsi_dir}/mask.tif'
    p2 = f'{vsi_dir}/mask_copy.tif'
    with self._exceptions_enabled():
      with self.driver.Create(p1, 100, 100) as ds:
        ds.GetRasterBand(1).Fill(255)
        ds.CreateMaskBand(gdal.GMF_PER_DATASET)

      with self._capture_errors() as errors1, gdal.Open(p1) as ds:
        ds.BuildOverviews('NEAR', overviewlist=[2])
        self.assertEqual(
            ds.GetRasterBand(1).GetOverview(0).GetMaskFlags(),
            gdal.GMF_ALL_VALID,
        )
      self.assertTrue(
          any(
              'Building external overviews whereas there is an internal mask'
              in msg
              for _, _, msg in errors1
          ),
          errors1,
      )

      with (
          self._capture_errors() as errors2,
          gdal.Open(p1) as src_ds,
          self.driver.CreateCopy(
              p2, src_ds, options=['COPY_SRC_OVERVIEWS=YES']
          ) as ds,
      ):
        self.assertIsNotNone(ds)
      self.assertTrue(
          any(
              'lacks overviews on the mask band' in msg for _, _, msg in errors2
          ),
          errors2,
      )
      with gdal.Open(p1) as ds:
        self.assertEqual(
            ds.GetRasterBand(1).GetMaskFlags(), gdal.GMF_PER_DATASET
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetOverview(0).GetMaskFlags(),
            gdal.GMF_ALL_VALID,
        )

  # Upstream: test_tiff_write_no_gdal_metadata_tag_for_ycbcr_jpeg
  def test_ycbcr_jpeg_omits_gdal_metadata_tag(self) -> None:
    vsi_dir = self._vsimem_dir('ycbcr_no_md_tag')
    p1 = f'{vsi_dir}/ycbcr1.tif'
    p2 = f'{vsi_dir}/ycbcr2.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          p1,
          16,
          16,
          3,
          gdal.GDT_Byte,
          options=['PHOTOMETRIC=YCBCR', 'COMPRESS=JPEG'],
      ):
        pass
      self.assertIsNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      with gdal.Open(p1) as ds:
        self.assertIsNone(
            ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
        )
        with self.driver.CreateCopy(
            p2, ds, options=['PHOTOMETRIC=YCBCR', 'COMPRESS=JPEG']
        ):
          pass
      with gdal.Open(p2) as ds:
        self.assertIsNone(
            ds.GetMetadataItem('TIFFTAG_GDAL_METADATA', '_DEBUG_')
        )
        self.assertEqual(
            ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
        )

  # Upstream: test_tiff_write_setgeotransform_flush
  def test_repeated_flush_after_setgeotransform_bounded_size(self) -> None:
    vsi_dir = self._vsimem_dir('gt_flush')
    path = f'{vsi_dir}/gt_flush.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 1, 1):
        pass
      with gdal.Open(path, gdal.GA_Update) as ds:
        ds.SetGeoTransform([2, 0, 1, 49, 0, -1])
        for _ in range(10):
          ds.FlushCache()
      self.assertLess(gdal.VSIStatL(path).size, 1000)

  # Upstream: test_tiff_write_compression_create_and_createcopy
  def test_compression_levels_apply_in_create_and_createcopy(self) -> None:
    vsi_dir = self._vsimem_dir('comp_create_cc')
    tmpfile = f'{vsi_dir}/comp.tif'
    cases = [
        (['COMPRESS=DEFLATE', 'ZLEVEL=1'], ['COMPRESS=DEFLATE', 'ZLEVEL=9']),
        (
            ['COMPRESS=LZMA', 'LZMA_PRESET=1'],
            ['COMPRESS=LZMA', 'LZMA_PRESET=9'],
        ),
        (
            ['COMPRESS=JPEG', 'JPEG_QUALITY=95'],
            ['COMPRESS=JPEG', 'JPEG_QUALITY=50'],
        ),
        (
            ['COMPRESS=ZSTD', 'ZSTD_LEVEL=1'],
            ['COMPRESS=ZSTD', 'ZSTD_LEVEL=9'],
        ),
        (
            ['COMPRESS=WEBP', 'WEBP_LEVEL=95'],
            ['COMPRESS=WEBP', 'WEBP_LEVEL=15'],
        ),
        (
            ['COMPRESS=JXL', 'JXL_LOSSLESS=YES'],
            ['COMPRESS=JXL', 'JXL_LOSSLESS=NO'],
        ),
        (
            ['COMPRESS=JXL', 'JXL_LOSSLESS=YES', 'JXL_EFFORT=3'],
            ['COMPRESS=JXL', 'JXL_LOSSLESS=YES', 'JXL_EFFORT=9'],
        ),
        (
            ['COMPRESS=JXL', 'JXL_LOSSLESS=NO', 'JXL_DISTANCE=0.1'],
            ['COMPRESS=JXL', 'JXL_LOSSLESS=NO', 'JXL_DISTANCE=3'],
        ),
    ]
    all_cases: list[tuple[list[str], list[str]]] = []
    for before, after in cases:
      all_cases.append((before, after))
      all_cases.append((
          self._tsan_safe_options(
              [*before, 'COPY_SRC_OVERVIEWS=YES', 'TILED=YES', 'NUM_THREADS=2']
          ),
          self._tsan_safe_options(
              [*after, 'COPY_SRC_OVERVIEWS=YES', 'TILED=YES', 'NUM_THREADS=2']
          ),
      ))
    with (
        self._exceptions_enabled(),
        gdal.Open(gcore_util.GetTestFilePath('small_world.tif')) as src_ds,
    ):
      xsize, ysize, bands = (
          src_ds.RasterXSize,
          src_ds.RasterYSize,
          src_ds.RasterCount,
      )
      data = src_ds.ReadRaster()
      for before, after in all_cases:
        with self.subTest(before=before, after=after):
          with self.driver.Create(
              tmpfile, xsize, ysize, bands, options=before
          ) as ds:
            ds.WriteRaster(0, 0, xsize, ysize, data)
          size_before = gdal.VSIStatL(tmpfile).size
          with self.driver.Create(
              tmpfile, xsize, ysize, bands, options=after
          ) as ds:
            ds.WriteRaster(0, 0, xsize, ysize, data)
          if before[0] == 'COMPRESS=DEFLATE':
            # zlib_rs randomizes levels 1..9 under debug_assertions.
            self.assertLessEqual(gdal.VSIStatL(tmpfile).size, size_before)
          else:
            self.assertLess(gdal.VSIStatL(tmpfile).size, size_before)

          with self.driver.CreateCopy(tmpfile, src_ds, options=before):
            pass
          cc_before = gdal.VSIStatL(tmpfile).size
          with self.driver.CreateCopy(tmpfile, src_ds, options=after):
            pass
          if before[0] == 'COMPRESS=DEFLATE':
            self.assertLessEqual(gdal.VSIStatL(tmpfile).size, cc_before)
          else:
            self.assertLess(gdal.VSIStatL(tmpfile).size, cc_before)

  # Upstream: test_tiff_write_too_many_tiles
  def test_too_many_tiles_error(self) -> None:
    vsi_dir = self._vsimem_dir('too_many_tiles')
    vrt_xml = (
        '<VRTDataset rasterXSize="40000000" rasterYSize="40000000">'
        '<VRTRasterBand dataType="Byte" band="1"/></VRTDataset>'
    )
    vrt_path = f'{vsi_dir}/huge.vrt'
    gdal.FileFromMemBuffer(vrt_path, vrt_xml.encode('ascii'))
    with self._exceptions_enabled(), gdal.quiet_errors():
      with gdal.Open(vrt_xml) as src_ds:
        with self.assertRaisesRegex(
            RuntimeError, 'File too large regarding tile size'
        ):
          self.driver.CreateCopy(
              f'{vsi_dir}/out.tif', src_ds, options=['TILED=YES']
          )
      with (
          gdal.Open(vrt_path) as src_ds,
          gdal.config_option('GDAL_TIFF_OVR_BLOCKSIZE', '128'),
      ):
        with self.assertRaisesRegex(
            RuntimeError, 'File too large regarding tile size'
        ):
          src_ds.BuildOverviews('NEAR', [2])

  # Upstream: test_tiff_write_jpeg_incompatible_of_paletted
  def test_jpeg_incompatible_with_paletted_dataset(self) -> None:
    vsi_dir = self._vsimem_dir('jpeg_paletted_err')
    pal_path = f'{vsi_dir}/pal.tif'
    out_path = f'{vsi_dir}/out.tif'
    self._create_paletted_tiff(pal_path)
    with self._exceptions_enabled(), gdal.quiet_errors():
      with gdal.Open(pal_path) as src_ds:
        with self.assertRaisesRegex(RuntimeError, r'JPEG|color table|paletted'):
          self.driver.CreateCopy(out_path, src_ds, options=['COMPRESS=JPEG'])

  # Upstream: test_tiff_write_internal_ovr_blocksize,
  # internal_ovr_default_blocksize
  @parameterized.named_parameters(
      ('override_64', True, 64, None),
      ('override_256_threads8', True, 256, 8),
      ('default_64', False, 64, None),
      ('default_256_threads8', False, 256, 8),
  )
  def test_internal_overview_blocksize(
      self, override_opt: bool, block_size: int, num_threads: int | None
  ) -> None:
    vsi_dir = self._vsimem_dir(f'ovr_bs_{override_opt}_{block_size}')
    fname = f'{vsi_dir}/ovr_bs.tif'
    with (
        self._exceptions_enabled(),
        gdal.Open(gcore_util.GetTestFilePath('gtiff/utm.tif')) as src_ds,
    ):
      data = src_ds.GetRasterBand(1).ReadRaster(0, 0, 512, 512, 1024, 1024)
      create_bs = 512 if override_opt else block_size
      with self.driver.Create(
          fname,
          1024,
          1024,
          1,
          options=[
              'TILED=YES',
              'COMPRESS=LZW',
              f'BLOCKXSIZE={create_bs}',
              f'BLOCKYSIZE={create_bs}',
          ],
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 1024, 1024, data)
        opts: dict[str, str] = {}
        if override_opt:
          opts['GDAL_TIFF_OVR_BLOCKSIZE'] = str(block_size)
        if num_threads is not None:
          opts['GDAL_NUM_THREADS'] = self._tsan_safe_threads(num_threads)
        with gdal.config_options(opts):
          ds.BuildOverviews('AVERAGE', overviewlist=[2])
      with gdal.Open(fname) as ds:
        self.assertEqual(
            ds.GetRasterBand(1).GetOverview(0).GetBlockSize(),
            [block_size, block_size],
        )

  # Upstream: test_tiff_write_lerc_float
  @parameterized.named_parameters(
      ('float32', gdal.GDT_Float32, 'f'),
      ('float64', gdal.GDT_Float64, 'd'),
  )
  def test_lerc_float_roundtrip(self, gdal_dt: int, struct_type: str) -> None:
    vsi_dir = self._vsimem_dir(f'lerc_float_{struct_type}')
    out_path = f'{vsi_dir}/out.tif'
    raw = struct.pack(struct_type * 2, 0.5, 1.5)
    with self._exceptions_enabled():
      with gdal.GetDriverByName('MEM').Create('', 2, 1, 1, gdal_dt) as src_ds:
        src_ds.GetRasterBand(1).WriteRaster(0, 0, 2, 1, raw)
        with self.driver.CreateCopy(
            out_path, src_ds, options=['COMPRESS=LERC']
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            struct.unpack(struct_type * 2, ds.ReadRaster()), (0.5, 1.5)
        )

  # Upstream: test_tiff_write_lerc_float_with_nan
  def test_lerc_float_with_nan(self) -> None:
    vsi_dir = self._vsimem_dir('lerc_float_nan')
    out_path = f'{vsi_dir}/nan.tif'
    # Google3 provides LERC via libtiff's HAVE_LERC while GDAL's own
    # LERC_SUPPORT macro (geotiff.cpp:1660) is undefined.
    self.assertIsNone(self.driver.GetMetadataItem('LERC_VERSION_MAJOR', 'LERC'))
    self.assertTrue(self._check_libtiff_at_least(4, 6, 1))

    value_sets = [
        [(0.5,)],
        [(0.5, 1.5)],
        [(math.nan,)],
        [(0.5, math.nan)],
        [(0.5, 0.75, 1.0), (1.5, 1.75, 2.0)],
        [(math.nan,), (math.nan,)],
        [(0.5, math.nan, 1.0), (1.5, math.nan, 2.0)],
        [(0.5, math.nan, 1.0), (1.5, 1.75, math.nan)],
    ]
    mem_drv = gdal.GetDriverByName('MEM')
    with self._exceptions_enabled():
      for gdal_dt, np_dt in (
          (gdal.GDT_Float32, np.float32),
          (gdal.GDT_Float64, np.float64),
      ):
        for repeat in (1, 100):
          for interleave in ('PIXEL', 'BAND'):
            for values in value_sets:
              nbands = len(values)
              width = len(values[0]) * repeat
              with mem_drv.Create('', width, 1, nbands, gdal_dt) as src_ds:
                expected_bands = [
                    np.asarray(values[b] * repeat, dtype=np_dt).reshape(
                        1, width
                    )
                    for b in range(nbands)
                ]
                for b in range(nbands):
                  src_ds.GetRasterBand(b + 1).WriteArray(expected_bands[b])
                with self.driver.CreateCopy(
                    out_path,
                    src_ds,
                    options=['COMPRESS=LERC', f'INTERLEAVE={interleave}'],
                ):
                  pass
              with gdal.Open(out_path) as ds:
                for b in range(nbands):
                  np.testing.assert_array_equal(
                      ds.GetRasterBand(b + 1).ReadAsArray(), expected_bands[b]
                  )

  # Upstream: test_tiff_write_lerc_float_with_nan_random
  @parameterized.named_parameters(
      ('striped', False),
      ('tiled', True),
  )
  def test_lerc_float_with_nan_random_masks(self, tiled: bool) -> None:
    if tiled:
      # TODO: b/335317901 - Re-enable once third_party/lerc Lerc2.cpp:2090
      # fixes misaligned pointer reads on uncompressed (comprFlag == 0) tiles.
      self.skipTest(
          'Tiled LERC NaN decode hits third_party/lerc Lerc2.cpp:2090'
          ' alignment UB'
      )
    vsi_dir = self._vsimem_dir(f'lerc_nan_rand_{tiled}')
    out_path = f'{vsi_dir}/rand.tif'
    width, height, bands = 128, 128, 100
    rng = np.random.default_rng(42)
    arr = rng.normal(size=(bands, height, width)).astype(np.float32)
    for b in range(bands):
      frac = 0.33 if (b % 2) == 0 else 0.67
      mask = rng.random((height, width)) < frac
      arr[b][mask] = np.nan

    options = (
        ['COMPRESS=LERC', 'TILED=YES', 'BLOCKXSIZE=96', 'BLOCKYSIZE=112']
        if tiled
        else ['COMPRESS=LERC', 'BLOCKYSIZE=112']
    )
    with self._exceptions_enabled():
      with gdal.GetDriverByName('MEM').Create(
          '', width, height, bands, gdal.GDT_Float32
      ) as src_ds:
        src_ds.WriteArray(arr)
        with self.driver.CreateCopy(out_path, src_ds, options=options):
          pass
      with gdal.Open(out_path) as ds:
        np.testing.assert_array_equal(ds.ReadAsArray(), arr)

  # Upstream: test_tiff_write_jpegxl_byte_single_band
  @parameterized.named_parameters(
      ('lossless_yes_md_yes', 'YES', True),
      ('lossless_yes_md_no', 'YES', False),
      ('lossless_no_md_yes', 'NO', True),
      ('lossless_no_md_no', 'NO', False),
      ('lossless_default_md_yes', None, True),
      ('lossless_default_md_no', None, False),
  )
  def test_jpegxl_byte_single_band(
      self, lossless: str | None, write_is_md: bool
  ) -> None:
    vsi_dir = self._vsimem_dir(f'jxl_1b_{lossless}_{write_is_md}')
    out_path = f'{vsi_dir}/jxl.tif'
    options = ['COMPRESS=JXL']
    if lossless is not None:
      options.append(f'JXL_LOSSLESS={lossless}')
    if lossless == 'NO':
      options.extend(['JXL_DISTANCE=0.5', 'JXL_EFFORT=4'])

    with self._exceptions_enabled():
      with (
          gdal.config_option(
              'GTIFF_WRITE_IMAGE_STRUCTURE_METADATA',
              'YES' if write_is_md else 'NO',
          ),
          gdal.Open(gcore_util.GetTestFilePath('byte.tif')) as src_ds,
          self.driver.CreateCopy(out_path, src_ds, options=options),
      ):
        pass
      expected_rev = (
          'LOSSY'
          if lossless == 'NO'
          else ('LOSSLESS' if write_is_md else 'LOSSLESS (possibly)')
      )
      with gdal.Open(out_path) as ds:
        if write_is_md:
          self.assertEqual(
              ds.GetMetadataItem('JXL_LOSSLESS', '_DEBUG_'),
              '0' if lossless == 'NO' else '1',
          )
          if lossless == 'NO':
            self.assertEqual(
                float(ds.GetMetadataItem('JXL_DISTANCE', '_DEBUG_')), 0.5
            )
            self.assertEqual(ds.GetMetadataItem('JXL_EFFORT', '_DEBUG_'), '4')
        else:
          self.assertEqual(ds.GetMetadataItem('JXL_LOSSLESS', '_DEBUG_'), '1')
          self.assertEqual(
              float(ds.GetMetadataItem('JXL_DISTANCE', '_DEBUG_')), 1.0
          )
          self.assertEqual(ds.GetMetadataItem('JXL_EFFORT', '_DEBUG_'), '5')
        self.assertEqual(
            ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            expected_rev,
        )
        cs = ds.GetRasterBand(1).Checksum()
        if lossless == 'NO':
          self.assertNotIn(cs, (0, 4672))
        else:
          self.assertEqual(cs, 4672)

      with gdal.Open(out_path, gdal.GA_Update) as ds:
        if write_is_md:
          self.assertEqual(
              ds.GetMetadataItem('JXL_LOSSLESS', '_DEBUG_'),
              '0' if lossless == 'NO' else '1',
          )
        self.assertEqual(
            ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            expected_rev,
        )

  # Upstream: test_tiff_write_jpegxl_byte_three_band, uint16_single_band
  @parameterized.named_parameters(
      ('rgb_byte', 'rgbsmall.tif', 21212),
      ('uint16_single', 'uint16.tif', 4672),
  )
  def test_jpegxl_lossless_copy_roundtrip(
      self, src_name: str, expected_cs: int
  ) -> None:
    vsi_dir = self._vsimem_dir(f'jxl_rt_{src_name}')
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath(src_name)) as src_ds:
        expected_arr = src_ds.ReadAsArray()
        with self.driver.CreateCopy(out_path, src_ds, options=['COMPRESS=JXL']):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), expected_cs)
        np.testing.assert_array_equal(ds.ReadAsArray(), expected_arr)

  # Upstream: test_tiff_write_jpegxl_distance_warning
  def test_jpegxl_distance_warning_without_lossless_no(self) -> None:
    vsi_dir = self._vsimem_dir('jxl_dist_warn')
    with (
        self._exceptions_enabled(),
        gdal.Open(gcore_util.GetTestFilePath('stefan_full_rgba.tif')) as src_ds,
    ):
      with self._capture_errors() as warnings:
        with self.driver.CreateCopy(
            f'{vsi_dir}/warn.tif',
            src_ds,
            options=['COMPRESS=JXL', 'JXL_DISTANCE=3'],
        ):
          pass
      self.assertTrue(
          any(
              err_cls == gdal.CE_Warning
              and 'JXL_DISTANCE creation option is ignored' in msg
              for err_cls, _, msg in warnings
          ),
          warnings,
      )
      with self._capture_errors() as errors:
        with self.driver.CreateCopy(
            f'{vsi_dir}/ok.tif',
            src_ds,
            options=['COMPRESS=JXL', 'JXL_LOSSLESS=NO', 'JXL_DISTANCE=3'],
        ):
          pass
      self.assertEmpty(errors)

  # Upstream: test_tiff_write_jpegxl_alpha_distance_zero
  def test_jpegxl_alpha_distance_zero(self) -> None:
    vsi_dir = self._vsimem_dir('jxl_alpha_dist_zero')
    out_path = f'{vsi_dir}/out.tif'
    with (
        self._exceptions_enabled(),
        gdal.Open(gcore_util.GetTestFilePath('stefan_full_rgba.tif')) as src_ds,
    ):
      with self._capture_errors() as warnings:
        with self.driver.CreateCopy(
            f'{vsi_dir}/warn.tif',
            src_ds,
            options=['COMPRESS=JXL', 'JXL_ALPHA_DISTANCE=0'],
        ):
          pass
      self.assertTrue(
          any(
              err_cls == gdal.CE_Warning
              and 'JXL_ALPHA_DISTANCE creation option is ignored' in msg
              for err_cls, _, msg in warnings
          ),
          warnings,
      )
      with self._capture_errors() as errors:
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                'COMPRESS=JXL',
                'JXL_LOSSLESS=NO',
                'JXL_ALPHA_DISTANCE=0',
            ],
        ):
          pass
      self.assertEmpty(errors)
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            float(ds.GetMetadataItem('JXL_ALPHA_DISTANCE', 'IMAGE_STRUCTURE')),
            0.0,
        )
        self.assertNotEqual(
            ds.GetRasterBand(1).Checksum(), src_ds.GetRasterBand(1).Checksum()
        )
        self.assertEqual(
            ds.GetRasterBand(4).Checksum(), src_ds.GetRasterBand(4).Checksum()
        )

  # Upstream: test_tiff_write_jpegxl_five_bands_lossy, five_bands_lossless
  def test_jpegxl_five_bands_lossy_and_lossless(self) -> None:
    vsi_dir = self._vsimem_dir('jxl_5b')
    byte_path = gcore_util.GetTestFilePath('byte.tif')
    with self._exceptions_enabled():
      lossy_path = f'{vsi_dir}/lossy.tif'
      with gdal.Translate(
          lossy_path,
          byte_path,
          options=(
              '-co COMPRESS=JXL -co JXL_LOSSLESS=NO -co JXL_DISTANCE=3 '
              '-b 1 -b 1 -b 1 -b 1 -b 1'
          ),
      ):
        pass
      with gdal.Open(lossy_path) as ds:
        for b in (3, 4, 5):
          self.assertNotIn(ds.GetRasterBand(b).Checksum(), (0, 4672))

      lossless_path = f'{vsi_dir}/lossless.tif'
      with gdal.Translate(
          lossless_path,
          byte_path,
          options=(
              '-co COMPRESS=JXL -co JXL_LOSSLESS=YES -b 1 -b 1 -b 1 -b 1 -b 1'
          ),
      ):
        pass
      with gdal.Open(lossless_path) as ds:
        for b in range(1, 6):
          self.assertEqual(ds.GetRasterBand(b).Checksum(), 4672)

  # Upstream: test_tiff_write_jpegxl_float16
  def test_jpegxl_float16(self) -> None:
    vsi_dir = self._vsimem_dir('jxl_f16')
    out_path = f'{vsi_dir}/f16.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('gtiff/float16.tif')) as src_ds:
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=['COMPRESS=JXL', 'JXL_LOSSLESS=YES'],
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).DataType, gdal.GDT_Float16)
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  # Upstream: test_tiff_write_jpegxl_errors
  @parameterized.named_parameters(
      ('float64', gdal.GDT_Float64, None),
      ('nbits_1', gdal.GDT_Byte, 1),
  )
  def test_jpegxl_unsupported_types_error(
      self, dt: int, nbits: int | None
  ) -> None:
    vsi_dir = self._vsimem_dir(f'jxl_err_{dt}_{nbits}')
    opts = {'COMPRESS': 'JXL'}
    if nbits is not None:
      opts['NBITS'] = str(nbits)
    with self._exceptions_enabled(), gdal.quiet_errors():
      with self.assertRaisesRegex(RuntimeError, r'JXL|bits|data type'):
        self.driver.Create(f'{vsi_dir}/err.tif', 1, 1, 1, dt, options=opts)

  # Upstream: test_tiff_write_overviews_nan_nodata
  def test_overviews_with_nan_nodata(self) -> None:
    vsi_dir = self._vsimem_dir('ovr_nan_nodata')
    path = f'{vsi_dir}/nan_ovr.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          32,
          32,
          1,
          gdal.GDT_Float32,
          options=['TILED=YES', 'SPARSE_OK=YES'],
      ) as ds:
        ds.GetRasterBand(1).SetNoDataValue(math.nan)
        ds.BuildOverviews('NONE', [2, 4])
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetOverviewCount(), 2)
        self.assertTrue(math.isnan(ds.GetRasterBand(1).GetNoDataValue()))

  # Upstream: test_tiff_write_coordinate_epoch
  def test_coordinate_epoch_roundtrip(self) -> None:
    vsi_dir = self._vsimem_dir('coord_epoch')
    path = f'{vsi_dir}/epoch.tif'
    with self._exceptions_enabled():
      srs = osr.SpatialReference()
      srs.ImportFromEPSG(4326)
      srs.SetCoordinateEpoch(2021.3)
      with self.driver.Create(path, 1, 1) as ds:
        ds.SetGeoTransform([0, 1, 0, 0, 0, -1])
        ds.SetSpatialRef(srs)
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetSpatialRef().GetCoordinateEpoch(), 2021.3)

  # Upstream: test_tiff_write_multiple_ifds_directory_rewriting
  @parameterized.named_parameters(
      ('reopen', True),
      ('in_same_open', False),
  )
  def test_multiple_ifds_directory_rewriting(self, reopen: bool) -> None:
    vsi_dir = self._vsimem_dir(f'multi_ifd_{reopen}')
    path = f'{vsi_dir}/multi.tif'
    with self._exceptions_enabled():
      with contextlib.ExitStack() as stack:
        ds = stack.enter_context(
            self.driver.Create(
                path, 32, 32, options=['TILED=YES', 'SPARSE_OK=YES']
            )
        )
        ds.BuildOverviews('NONE', [2])
        if reopen:
          stack.close()
          ds = stack.enter_context(gdal.Open(path, gdal.GA_Update))
        ovr = ds.GetRasterBand(1).GetOverview(0)
        ovr.Fill(2)
        ovr.SetNoDataValue(0)
        ds.GetRasterBand(1).SetNoDataValue(3)
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetRasterBand(1).GetOverview(0).ComputeRasterMinMax(), (2.0, 2.0)
        )

  # Upstream: setspatialref_read_only, setspatialref_read_only_override_tifftags
  def test_setspatialref_read_only_pam_and_override(self) -> None:
    vsi_dir = self._vsimem_dir('ro_srs')
    p1 = f'{vsi_dir}/plain.tif'
    p2 = f'{vsi_dir}/override.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      srs4326 = osr.SpatialReference()
      srs4326.ImportFromEPSG(4326)
      srs32631 = osr.SpatialReference()
      srs32631.ImportFromEPSG(32631)
      srs32632 = osr.SpatialReference()
      srs32632.ImportFromEPSG(32632)

      with self.driver.Create(p1, 1, 1):
        pass
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.SetSpatialRef(srs4326), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.GetSpatialRef().GetAuthorityCode(None), '4326')

      with self.driver.Create(p2, 1, 1) as ds:
        self.assertEqual(ds.SetSpatialRef(srs32631), gdal.CE_None)
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.SetSpatialRef(srs4326), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetSpatialRef().GetAuthorityCode(None), '4326')
      with gdal.Open(p2, gdal.GA_Update) as ds:
        self.assertEqual(ds.SetSpatialRef(srs32632), gdal.CE_None)
      self.assertIsNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetSpatialRef().GetAuthorityCode(None), '32632')

  # Upstream: setgeotransform_read_only,
  # setgeotransform_read_only_override_tifftags
  def test_setgeotransform_read_only_pam_and_override(self) -> None:
    vsi_dir = self._vsimem_dir('ro_gt')
    p1 = f'{vsi_dir}/plain.tif'
    p2 = f'{vsi_dir}/override.tif'
    gt_pam = [2.0, 1.0, 0.0, 49.0, 0.0, -1.0]
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with self.driver.Create(p1, 1, 1):
        pass
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.SetGeoTransform(gt_pam), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      with gdal.Open(p1) as ds:
        self.assertEqual(list(ds.GetGeoTransform()), gt_pam)

      with self.driver.Create(p2, 1, 1) as ds:
        self.assertEqual(ds.SetGeoTransform([3, 1, 0, 50, 0, -1]), gdal.CE_None)
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.SetGeoTransform(gt_pam), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        self.assertEqual(list(ds.GetGeoTransform()), gt_pam)
      gt_upd = [4.0, 1.0, 0.0, 51.0, 0.0, -1.0]
      with gdal.Open(p2, gdal.GA_Update) as ds:
        self.assertEqual(ds.SetGeoTransform(gt_upd), gdal.CE_None)
      self.assertIsNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        self.assertEqual(list(ds.GetGeoTransform()), gt_upd)

  # Upstream: setgcps_read_only, setgcps_read_only_override_tifftags
  def test_setgcps_read_only_pam_and_override(self) -> None:
    vsi_dir = self._vsimem_dir('ro_gcps')
    p1 = f'{vsi_dir}/plain.tif'
    p2 = f'{vsi_dir}/override.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      srs4326 = osr.SpatialReference()
      srs4326.ImportFromEPSG(4326)
      gcp_pam = [gdal.GCP(0, 1, 2, 3, 4)]

      with self.driver.Create(p1, 1, 1):
        pass
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.SetGCPs(gcp_pam, srs4326), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      with gdal.Open(p1) as ds:
        got = ds.GetGCPs()
        self.assertLen(got, 1)
        self.assertEqual(
            (got[0].GCPPixel, got[0].GCPLine, got[0].GCPX, got[0].GCPY),
            (3, 4, 0, 1),
        )
        self.assertEqual(ds.GetGCPSpatialRef().GetAuthorityCode(None), '4326')

      with self.driver.Create(p2, 1, 1) as ds:
        self.assertEqual(
            ds.SetGCPs([gdal.GCP(5, 6, 7, 8, 9)], None), gdal.CE_None
        )
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.SetGCPs(gcp_pam, srs4326), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        got = ds.GetGCPs()
        self.assertLen(got, 1)
        self.assertEqual(
            (got[0].GCPPixel, got[0].GCPLine, got[0].GCPX, got[0].GCPY),
            (3, 4, 0, 1),
        )
        self.assertEqual(ds.GetGCPSpatialRef().GetAuthorityCode(None), '4326')

      with gdal.Open(p2, gdal.GA_Update) as ds:
        self.assertEqual(
            ds.SetGCPs([gdal.GCP(10, 11, 12, 13, 14)], None), gdal.CE_None
        )
      self.assertIsNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        got = ds.GetGCPs()
        self.assertLen(got, 1)
        self.assertEqual(
            (got[0].GCPPixel, got[0].GCPLine, got[0].GCPX, got[0].GCPY),
            (13, 14, 10, 11),
        )
        self.assertIsNone(ds.GetGCPSpatialRef())

  # Upstream: nodata_read_only, nodata_read_only_overriding_tifftags
  def test_nodata_read_only_pam_and_override(self) -> None:
    vsi_dir = self._vsimem_dir('ro_nodata')
    p1 = f'{vsi_dir}/plain.tif'
    p2 = f'{vsi_dir}/override.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with self.driver.Create(p1, 1, 1):
        pass
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(123), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      with gdal.Open(p1) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 123)
        self.assertEqual(ds.GetRasterBand(1).DeleteNoDataValue(), gdal.CE_None)
      with gdal.Open(p1) as ds:
        self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())

      with self.driver.Create(p2, 1, 1) as ds:
        self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(0), gdal.CE_None)
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(123), gdal.CE_None)
      self.assertIsNotNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 123)
      with gdal.Open(p2, gdal.GA_Update) as ds:
        self.assertEqual(ds.GetRasterBand(1).SetNoDataValue(1), gdal.CE_None)
      with gdal.Open(p2) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 1)

  # Upstream: dataset_setmetadata*_read_only, band_setmetadata*_read_only
  @parameterized.named_parameters(
      ('ds_item', False, False),
      ('ds_dict', False, True),
      ('band_item', True, False),
      ('band_dict', True, True),
  )
  def test_setmetadata_read_only_pam(
      self, on_band: bool, use_dict: bool
  ) -> None:
    vsi_dir = self._vsimem_dir(f'ro_md_{on_band}_{use_dict}')
    path = f'{vsi_dir}/md.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with self.driver.Create(path, 1, 1):
        pass
      with gdal.Open(path) as ds:
        obj = ds.GetRasterBand(1) if on_band else ds
        if use_dict:
          self.assertEqual(obj.SetMetadata({'FOO': 'BAR'}, 'BAZ'), gdal.CE_None)
        else:
          self.assertEqual(
              obj.SetMetadataItem('FOO', 'BAR', 'BAZ'), gdal.CE_None
          )
      self.assertIsNotNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        obj = ds.GetRasterBand(1) if on_band else ds
        self.assertEqual(obj.GetMetadataItem('FOO', 'BAZ'), 'BAR')

  # Upstream: setcolortable_read_only,
  # setcolortable_read_only_overriding_tifftags
  def test_setcolortable_read_only_pam_and_override(self) -> None:
    vsi_dir = self._vsimem_dir('ro_ct')
    p1 = f'{vsi_dir}/plain.tif'
    p2 = f'{vsi_dir}/override.tif'

    def make_ct(entry: tuple[int, int, int, int]) -> gdal.ColorTable:
      ct = gdal.ColorTable()
      ct.SetColorEntry(0, entry)
      return ct

    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with self.driver.Create(p1, 1, 1):
        pass
      with gdal.Open(p1) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(
            band.SetRasterColorTable(make_ct((1, 2, 3, 255))), gdal.CE_None
        )
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)
      self.assertIsNotNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      with gdal.Open(p1) as ds:
        band = ds.GetRasterBand(1)
        ct = band.GetRasterColorTable()
        self.assertIsNotNone(ct)
        self.assertEqual(ct.GetColorEntry(0), (1, 2, 3, 255))
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)

      with self.driver.Create(p2, 1, 1) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(
            band.SetRasterColorTable(make_ct((1, 2, 3, 255))), gdal.CE_None
        )
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)
      with gdal.Open(p2) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(
            band.SetRasterColorTable(make_ct((4, 5, 6, 255))), gdal.CE_None
        )
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)
      self.assertIsNotNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        band = ds.GetRasterBand(1)
        ct = band.GetRasterColorTable()
        self.assertIsNotNone(ct)
        self.assertEqual(ct.GetColorEntry(0), (4, 5, 6, 255))
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)
      with gdal.Open(p2, gdal.GA_Update) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(
            band.SetRasterColorTable(make_ct((7, 8, 9, 255))), gdal.CE_None
        )
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)
      self.assertIsNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      with gdal.Open(p2) as ds:
        band = ds.GetRasterBand(1)
        ct = band.GetRasterColorTable()
        self.assertIsNotNone(ct)
        self.assertEqual(ct.GetColorEntry(0), (7, 8, 9, 255))
        self.assertEqual(band.GetColorInterpretation(), gdal.GCI_PaletteIndex)

  # Upstream: test_tiff_write_incompatible_predictor
  @parameterized.named_parameters(
      ('uint16_pred2_nbits12', gdal.GDT_UInt16, ['PREDICTOR=2', 'NBITS=12']),
      ('uint32_pred3', gdal.GDT_UInt32, ['PREDICTOR=3']),
      ('uint16_pred_invalid', gdal.GDT_UInt16, ['PREDICTOR=invalid']),
  )
  def test_incompatible_predictor_fails(
      self, dt: int, options: list[str]
  ) -> None:
    vsi_dir = self._vsimem_dir(self.id().rsplit('.', 1)[-1])
    with self._exceptions_enabled(), gdal.quiet_errors():
      with self.assertRaisesRegex(RuntimeError, r'PREDICTOR|predictor'):
        self.driver.Create(
            f'{vsi_dir}/err.tif', 1, 1, 1, dt, [*options, 'COMPRESS=LZW']
        )

  # Upstream: test_tiff_write_predictor_2_float64
  def test_predictor_2_float64_roundtrip(self) -> None:
    self.assertTrue(self._check_libtiff_at_least(4, 3, 1))
    vsi_dir = self._vsimem_dir('pred2_f64')
    path = f'{vsi_dir}/out.tif'
    data = struct.pack('d' * 2, 1.0, 2.0)
    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          2,
          1,
          1,
          gdal.GDT_Float64,
          ['COMPRESS=LZW', 'PREDICTOR=2'],
      ) as ds:
        ds.GetRasterBand(1).WriteRaster(0, 0, 2, 1, data)
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('PREDICTOR', 'IMAGE_STRUCTURE'), '2'
        )
        self.assertEqual(ds.ReadRaster(), data)

  # Upstream: test_tiff_write_uint64, int64, uint64_nodata, int64_nodata
  @parameterized.named_parameters(
      ('uint64', gdal.GDT_UInt64, np.uint64, [0, (1 << 64) - 1], (1 << 64) - 1),
      (
          'int64',
          gdal.GDT_Int64,
          np.int64,
          [-(1 << 63), (1 << 63) - 1],
          -(1 << 63),
      ),
  )
  def test_64bit_integer_full_range_and_nodata(
      self,
      dt: int,
      np_dt: type[np.unsignedinteger | np.signedinteger],
      values: list[int],
      nodata: int,
  ) -> None:
    vsi_dir = self._vsimem_dir(f'64bit_{dt}')
    src_arr = np.array([values], dtype=np_dt)
    out_path = f'{vsi_dir}/full.tif'
    nd_path = f'{vsi_dir}/nd.tif'
    nd_copy = f'{vsi_dir}/nd_copy.tif'
    with self._exceptions_enabled():
      with gdal.GetDriverByName('MEM').Create('', 2, 1, 1, dt) as mem_ds:
        mem_ds.GetRasterBand(1).WriteArray(src_arr)
        with self.driver.CreateCopy(out_path, mem_ds):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).DataType, dt)
        np.testing.assert_array_equal(
            ds.GetRasterBand(1).ReadAsArray(), src_arr
        )

      with self.driver.Create(nd_path, 1, 1, 1, dt) as ds:
        self.assertEqual(
            ds.GetRasterBand(1).SetNoDataValue(nodata), gdal.CE_None
        )
      with gdal.Open(nd_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), nodata)
        with self.driver.CreateCopy(nd_copy, ds):
          pass
      with gdal.Open(nd_copy) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), nodata)

  # Upstream: test_tiff_write_alpha_ismaskband
  def test_alpha_band_reports_is_mask_band(self) -> None:
    vsi_dir = self._vsimem_dir('alpha_ismask')
    with self._exceptions_enabled():
      with self.driver.Create(f'{vsi_dir}/a.tif', 1, 1, 2) as ds:
        ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_AlphaBand)
        self.assertFalse(ds.GetRasterBand(1).IsMaskBand())
        self.assertTrue(ds.GetRasterBand(2).IsMaskBand())

  # Upstream: test_tiff_write_overview_building_and_approx_stats
  def test_overview_building_followed_by_approx_stats(self) -> None:
    vsi_dir = self._vsimem_dir('ovr_approx_stats')
    path = f'{vsi_dir}/ovr_stats.tif'
    with self._exceptions_enabled():
      with self.driver.Create(path, 512, 512):
        pass
      with gdal.Open(path) as ds:
        ds.BuildOverviews('NEAREST', [2, 4, 8])
        stats = ds.GetRasterBand(1).ComputeStatistics(True)
        self.assertEqual(stats, [0.0, 0.0, 0.0, 0.0])

  # Upstream: setgeotransform_and_setmetadata, setgeotransform_and_getspatialref
  def test_setgeotransform_interactions_in_update_mode(self) -> None:
    vsi_dir = self._vsimem_dir('gt_update_interactions')
    path = f'{vsi_dir}/gt.tif'
    with self._exceptions_enabled():
      for setmetadata_before in (True, False):
        with self.driver.Create(path, 1, 1) as ds:
          ds.SetGeoTransform([1, 2, 3, 4, 5, -6])
        with gdal.Open(path, gdal.GA_Update) as ds:
          if setmetadata_before:
            ds.SetMetadata([])
          ds.SetGeoTransform([10, 20, 30, 40, 50, -60])
          if not setmetadata_before:
            ds.SetMetadata([])
        with gdal.Open(path) as ds:
          self.assertEqual(
              ds.GetGeoTransform(), (10.0, 20.0, 30.0, 40.0, 50.0, -60.0)
          )

      for getspatialref_before in (True, False):
        with self.driver.Create(path, 1, 1) as ds:
          ds.SetGeoTransform([1, 2, 3, 4, 5, -6])
        with gdal.Open(path, gdal.GA_Update) as ds:
          if getspatialref_before:
            ds.GetSpatialRef()
          ds.SetGeoTransform([10, 20, 30, 40, 50, -60])
          if not getspatialref_before:
            ds.GetSpatialRef()
        with gdal.Open(path) as ds:
          self.assertEqual(
              ds.GetGeoTransform(), (10.0, 20.0, 30.0, 40.0, 50.0, -60.0)
          )

  # Upstream: test_tiff_write_createcopy_alpha_not_in_last_band
  @parameterized.named_parameters(
      ('baseline', ['PROFILE=BASELINE']),
      ('default', []),
  )
  def test_createcopy_alpha_not_in_last_band(self, options: list[str]) -> None:
    vsi_dir = self._vsimem_dir(f'alpha_not_last_{len(options)}')
    out_path = f'{vsi_dir}/out.tif'
    with (
        self._exceptions_enabled(),
        gdal.GetDriverByName('MEM').Create('', 1, 1, 6) as src_ds,
    ):
      src_ds.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand)
      with self.driver.CreateCopy(out_path, src_ds, options=options):
        pass
      self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,0,0,2,0'
        )
        self.assertEqual(
            [
                ds.GetRasterBand(i + 1).GetColorInterpretation()
                for i in range(6)
            ],
            [
                gdal.GCI_GrayIndex,
                gdal.GCI_Undefined,
                gdal.GCI_Undefined,
                gdal.GCI_Undefined,
                gdal.GCI_AlphaBand,
                gdal.GCI_Undefined,
            ],
        )

      with self.driver.CreateCopy(
          out_path, src_ds, options=['PHOTOMETRIC=RGB', *options]
      ):
        pass
      self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,2,0'
        )
        self.assertEqual(
            [
                ds.GetRasterBand(i + 1).GetColorInterpretation()
                for i in range(6)
            ],
            [
                gdal.GCI_RedBand,
                gdal.GCI_GreenBand,
                gdal.GCI_BlueBand,
                gdal.GCI_Undefined,
                gdal.GCI_AlphaBand,
                gdal.GCI_Undefined,
            ],
        )

      src_ds.GetRasterBand(1).SetColorInterpretation(gdal.GCI_RedBand)
      src_ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_GreenBand)
      src_ds.GetRasterBand(3).SetColorInterpretation(gdal.GCI_BlueBand)
      with self.driver.CreateCopy(out_path, src_ds, options=options):
        pass
      self.assertIsNone(gdal.VSIStatL(f'{out_path}.aux.xml'))
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('TIFFTAG_EXTRASAMPLES', '_DEBUG_'), '0,2,0'
        )
        self.assertEqual(
            [
                ds.GetRasterBand(i + 1).GetColorInterpretation()
                for i in range(6)
            ],
            [
                gdal.GCI_RedBand,
                gdal.GCI_GreenBand,
                gdal.GCI_BlueBand,
                gdal.GCI_Undefined,
                gdal.GCI_AlphaBand,
                gdal.GCI_Undefined,
            ],
        )

  # Upstream: test_tiff_write_jpegxl_band_combinations
  @parameterized.named_parameters(
      ('band_interleave', ['TILED=YES', 'COMPRESS=JXL', 'INTERLEAVE=BAND']),
      ('pixel_interleave', ['TILED=YES', 'COMPRESS=JXL', 'INTERLEAVE=PIXEL']),
  )
  def test_jpegxl_band_combinations(self, copts: list[str]) -> None:
    vsi_dir = self._vsimem_dir(f'jxl_combos_{copts[2]}')
    out_path = f'{vsi_dir}/jxl.tif'
    ci_lists = [
        [gdal.GCI_RedBand],
        [gdal.GCI_RedBand, gdal.GCI_Undefined],
        [gdal.GCI_RedBand, gdal.GCI_AlphaBand],
        [gdal.GCI_Undefined, gdal.GCI_AlphaBand],
        [gdal.GCI_RedBand, gdal.GCI_GreenBand, gdal.GCI_BlueBand],
        [
            gdal.GCI_RedBand,
            gdal.GCI_GreenBand,
            gdal.GCI_BlueBand,
            gdal.GCI_AlphaBand,
        ],
        [
            gdal.GCI_RedBand,
            gdal.GCI_GreenBand,
            gdal.GCI_BlueBand,
            gdal.GCI_AlphaBand,
            gdal.GCI_Undefined,
        ],
        [
            gdal.GCI_RedBand,
            gdal.GCI_GreenBand,
            gdal.GCI_BlueBand,
            gdal.GCI_Undefined,
            gdal.GCI_Undefined,
        ],
        [
            gdal.GCI_RedBand,
            gdal.GCI_GreenBand,
            gdal.GCI_BlueBand,
            gdal.GCI_Undefined,
            gdal.GCI_AlphaBand,
        ],
        [
            gdal.GCI_RedBand,
            gdal.GCI_GreenBand,
            gdal.GCI_AlphaBand,
            gdal.GCI_Undefined,
            gdal.GCI_BlueBand,
        ],
    ]
    with (
        self._exceptions_enabled(),
        gdal.GetDriverByName('MEM').Create('', 64, 64, 6) as src_ds,
    ):
      for b in range(6):
        bnd = src_ds.GetRasterBand(b + 1)
        bnd.Fill(b + 1)
        bnd.FlushCache()
      src_cs = [src_ds.GetRasterBand(b + 1).Checksum() for b in range(6)]
      for dt in (gdal.GDT_Byte, gdal.GDT_UInt16, gdal.GDT_Float32):
        for cilist in ci_lists:
          with self.subTest(dt=dt, cilist=cilist):
            band_list = [idx + 1 for idx in range(len(cilist))]
            with gdal.Translate(
                '', src_ds, format='vrt', bandList=band_list, outputType=dt
            ) as vrt_ds:
              for idx, ci in enumerate(cilist):
                vrt_ds.GetRasterBand(idx + 1).SetColorInterpretation(ci)
              with gdal.Translate(out_path, vrt_ds, creationOptions=copts):
                pass
            with self._capture_errors() as errors, gdal.Open(out_path) as ds:
              for idx in range(len(cilist)):
                self.assertEqual(
                    ds.GetRasterBand(idx + 1).Checksum(), src_cs[idx]
                )
              self.assertEmpty(errors)
              if 'INTERLEAVE=PIXEL' in copts:
                jxl_off = ds.GetRasterBand(1).GetMetadataItem(
                    'BLOCK_OFFSET_0_0', 'TIFF'
                )
                with gdal.Open(
                    f'/vsisubfile/{jxl_off}_-1,{out_path}'
                ) as jxl_ds:
                  for idx, ci in enumerate(cilist):
                    self.assertEqual(
                        jxl_ds.GetRasterBand(idx + 1).Checksum(), src_cs[idx]
                    )
                    if ci == gdal.GCI_AlphaBand:
                      self.assertEqual(
                          jxl_ds.GetRasterBand(
                              idx + 1
                          ).GetColorInterpretation(),
                          gdal.GCI_AlphaBand,
                      )
                  if cilist[:3] == [
                      gdal.GCI_RedBand,
                      gdal.GCI_GreenBand,
                      gdal.GCI_BlueBand,
                  ]:
                    for idx, ci in enumerate(cilist[:3]):
                      self.assertEqual(
                          jxl_ds.GetRasterBand(
                              idx + 1
                          ).GetColorInterpretation(),
                          ci,
                      )

  # Upstream: test_tiff_write_webp_overview_turn_on_lossy_if_webp_level
  def test_webp_overview_switches_to_lossy_with_webp_level(self) -> None:
    vsi_dir = self._vsimem_dir('webp_ovr_lossy')
    path = f'{vsi_dir}/webp.tif'
    with self._exceptions_enabled():
      with gdal.Translate(
          path,
          gcore_util.GetTestFilePath('small_world.tif'),
          options='-outsize 10 10 -co COMPRESS=WEBP -co WEBP_LOSSLESS=YES',
      ) as ds:
        ds.BuildOverviews('NEAR', [2], options=['WEBP_LEVEL=50'])
      with gdal.Open(path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            'LOSSLESS',
        )
        self.assertEqual(
            ds.GetRasterBand(1)
            .GetOverview(0)
            .GetDataset()
            .GetMetadataItem('COMPRESSION_REVERSIBILITY', 'IMAGE_STRUCTURE'),
            'LOSSY',
        )

  # Upstream: test_tiff_write_lossless_extraction_of_JPEG_tile
  @parameterized.named_parameters(
      ('ycbcr', '-co PHOTOMETRIC=YCBCR'),
      ('default', ''),
  )
  def test_lossless_extraction_of_jpeg_tile(self, extra_opts: str) -> None:
    vsi_dir = self._vsimem_dir(f'extract_jpeg_{len(extra_opts)}')
    tif_path = f'{vsi_dir}/tile.tif'
    jpg_path = f'{vsi_dir}/tile.jpg'
    with self._exceptions_enabled():
      with gdal.Translate(
          tif_path,
          gcore_util.GetTestFilePath('small_world.tif'),
          options=(
              '-co TILED=YES -co BLOCKXSIZE=128 -co BLOCKYSIZE=128 '
              f'-co COMPRESS=JPEG {extra_opts}'
          ),
      ):
        pass
      with gdal.Translate(
          jpg_path,
          tif_path,
          options='-srcwin 0 0 128 128 -co LOSSLESS_COPY=YES',
      ):
        pass
      with gdal.Open(tif_path) as gtiff_ds, gdal.Open(jpg_path) as jpeg_ds:
        self.assertEqual(
            jpeg_ds.ReadRaster(), gtiff_ds.ReadRaster(0, 0, 128, 128)
        )

  # Upstream: test_tiff_write_lossless_extraction_of_JPEGXL_tile
  def test_lossless_extraction_of_jpegxl_tile(self) -> None:
    vsi_dir = self._vsimem_dir('extract_jxl')
    tif_path = f'{vsi_dir}/tile.tif'
    jxl_path = f'{vsi_dir}/tile.jxl'
    with self._exceptions_enabled():
      with gdal.Translate(
          tif_path,
          gcore_util.GetTestFilePath('small_world.tif'),
          options=(
              '-co TILED=YES -co BLOCKXSIZE=128 -co BLOCKYSIZE=128 '
              '-co COMPRESS=JXL'
          ),
      ):
        pass
      with gdal.Translate(
          jxl_path,
          tif_path,
          options='-srcwin 128 0 128 128 -co LOSSLESS_COPY=YES -co LOSSLESS=NO',
      ):
        pass
      self.assertIsNone(gdal.VSIStatL(f'{jxl_path}.aux.xml'))
      with gdal.Open(tif_path) as gtiff_ds, gdal.Open(jxl_path) as jxl_ds:
        gt_src = gtiff_ds.GetGeoTransform()
        self.assertEqual(
            jxl_ds.GetGeoTransform()[0], gt_src[0] + 128 * gt_src[1]
        )
        self.assertEqual(
            jxl_ds.ReadRaster(), gtiff_ds.ReadRaster(128, 0, 128, 128)
        )

  # Upstream: test_tiff_write_band_block_cache_bypass_optim
  @parameterized.named_parameters(
      (
          'tiled_aligned',
          128,
          64,
          1,
          gdal.GDT_Byte,
          'BAND',
          True,
          32,
          16,
          gdal.GDT_Byte,
      ),
      (
          'diff_write_dt',
          128,
          64,
          1,
          gdal.GDT_Byte,
          'BAND',
          True,
          32,
          16,
          gdal.GDT_UInt16,
      ),
      (
          'uint16',
          128,
          64,
          1,
          gdal.GDT_UInt16,
          'BAND',
          True,
          32,
          16,
          gdal.GDT_UInt16,
      ),
      (
          'non_multiple',
          130,
          65,
          1,
          gdal.GDT_Byte,
          'BAND',
          True,
          32,
          16,
          gdal.GDT_Byte,
      ),
      (
          'multi_band',
          128,
          64,
          2,
          gdal.GDT_Byte,
          'BAND',
          True,
          32,
          16,
          gdal.GDT_Byte,
      ),
      (
          'non_tiled',
          128,
          64,
          1,
          gdal.GDT_Byte,
          'BAND',
          False,
          128,
          16,
          gdal.GDT_Byte,
      ),
  )
  def test_band_block_cache_bypass_optim(
      self,
      xsize: int,
      ysize: int,
      nbands: int,
      dt: int,
      interleave: str,
      tiled: bool,
      blockxsize: int,
      blockysize: int,
      write_dt: int,
  ) -> None:
    vsi_dir = self._vsimem_dir(
        f'band_bypass_{xsize}_{nbands}_{dt}_{tiled}_{write_dt}'
    )
    out_path = f'{vsi_dir}/out.tif'
    np_dt = np.uint8 if dt == gdal.GDT_Byte else np.uint16
    maxval = 255 if dt == gdal.GDT_Byte else 65535
    write_dt_size = gdal.GetDataTypeSize(write_dt) // 8
    options = [
        f'INTERLEAVE={interleave}',
        *(('TILED=YES',) if tiled else ()),
        f'BLOCKXSIZE={blockxsize}',
        f'BLOCKYSIZE={blockysize}',
    ]
    pattern = (
        (np.arange(xsize * ysize) % maxval).astype(np_dt).reshape(ysize, xsize)
    )
    zeros = np.zeros((ysize, xsize), dtype=np_dt)

    windows: list[tuple[str, int, int, int, int, bool]] = []
    cx = blockxsize * 2 if blockxsize < xsize else 0
    cw = blockxsize if blockxsize < xsize else xsize
    windows.append(('mid', cx, blockysize * 3, cw, blockysize, False))
    windows.append(('mid_transposed', cx, blockysize * 3, cw, blockysize, True))
    if blockxsize < xsize:
      rx = ((xsize - 1) // blockxsize) * blockxsize
      windows.append((
          'right',
          rx,
          blockysize * 3,
          min(blockxsize, xsize - rx),
          blockysize,
          False,
      ))
    by = ((ysize - 1) // blockysize) * blockysize
    windows.append(('bottom', cx, by, cw, min(blockysize, ysize - by), False))
    windows.append(('whole', 0, 0, xsize, ysize, False))

    with (
        self._exceptions_enabled(),
        gdal.GetDriverByName('MEM').Create(
            '', xsize, ysize, nbands, dt
        ) as mem_ds,
    ):
      mem_band = mem_ds.GetRasterBand(1)
      for label, xoff, yoff, width, height, transposed in windows:
        with self.subTest(window=label):
          kw: dict[str, int] = {'buf_type': write_dt}
          if transposed:
            kw['buf_pixel_space'] = write_dt_size * height
            kw['buf_line_space'] = write_dt_size
          mem_band.WriteArray(pattern)
          data = mem_band.ReadRaster(xoff, yoff, width, height, **kw)
          mem_band.WriteArray(zeros)
          mem_band.WriteRaster(xoff, yoff, width, height, data, **kw)
          with self.driver.Create(
              out_path, xsize, ysize, nbands, dt, options=options
          ) as ds:
            band1 = ds.GetRasterBand(1)
            self.assertEqual(
                band1.GetMetadataItem('HAS_BLOCK_CACHE', '_DEBUG_'), '0'
            )
            band1.WriteRaster(xoff, yoff, width, height, data, **kw)
            self.assertEqual(
                band1.GetMetadataItem('HAS_BLOCK_CACHE', '_DEBUG_'), '0'
            )
          with gdal.Open(out_path) as ds:
            self.assertEqual(
                ds.GetRasterBand(1).ReadRaster(), mem_band.ReadRaster()
            )

  # Upstream: test_tiff_write_band_block_cache_bypass_optim_non_triggered
  def test_band_block_cache_bypass_non_triggered(self) -> None:
    vsi_dir = self._vsimem_dir('band_bypass_non_trig')
    out_path = f'{vsi_dir}/out.tif'
    xsize, ysize, blockx, blocky = 128, 64, 32, 16
    options = [
        'INTERLEAVE=BAND',
        'TILED=YES',
        f'BLOCKXSIZE={blockx}',
        f'BLOCKYSIZE={blocky}',
    ]
    full_buf = bytes(blockx * blocky)
    with self._exceptions_enabled():
      with self.driver.Create(
          out_path, xsize, ysize, 1, gdal.GDT_Byte, options=options
      ) as ds:
        band = ds.GetRasterBand(1)
        band.WriteRaster(0, 0, blockx, blocky, full_buf)
        self.assertEqual(
            band.GetMetadataItem('HAS_BLOCK_CACHE', '_DEBUG_'), '0'
        )

      cases = [
          ('unaligned_left', (1, 0, blockx, blocky, full_buf, {}), [], None),
          (
              'unaligned_right',
              (0, 0, blockx - 1, blocky, bytes((blockx - 1) * blocky), {}),
              [],
              None,
          ),
          ('unaligned_top', (0, 1, blockx, blocky, full_buf, {}), [], None),
          (
              'unaligned_bottom',
              (0, 0, blockx, blocky - 1, bytes(blockx * (blocky - 1)), {}),
              [],
              None,
          ),
          ('prior_read', (0, 0, blockx, blocky, full_buf, {}), [], 'read'),
          ('prior_fill', (0, 0, blockx, blocky, full_buf, {}), [], 'fill'),
          ('nbits_7', (0, 0, blockx, blocky, full_buf, {}), ['NBITS=7'], None),
          (
              'buf_xsize',
              (
                  0,
                  0,
                  blockx,
                  blocky,
                  bytes((blockx - 1) * blocky),
                  {'buf_xsize': blockx - 1},
              ),
              [],
              None,
          ),
          (
              'buf_ysize',
              (
                  0,
                  0,
                  blockx,
                  blocky,
                  bytes(blockx * (blocky - 1)),
                  {'buf_ysize': blocky - 1},
              ),
              [],
              None,
          ),
      ]
      for label, (x, y, w, h, buf, kw), extra_opts, pre_op in cases:
        with self.subTest(case=label):
          with self.driver.Create(
              out_path,
              xsize,
              ysize,
              1,
              gdal.GDT_Byte,
              options=options + extra_opts,
          ) as ds:
            band = ds.GetRasterBand(1)
            if pre_op == 'read':
              band.ReadRaster()
            elif pre_op == 'fill':
              band.Fill(0)
            band.WriteRaster(x, y, w, h, buf, **kw)
            self.assertEqual(
                band.GetMetadataItem('HAS_BLOCK_CACHE', '_DEBUG_'), '1'
            )

  # Upstream: test_tiff_write_dataset_block_cache_bypass_optim
  @parameterized.named_parameters(
      (
          'tiled_aligned',
          128,
          64,
          3,
          gdal.GDT_Byte,
          'PIXEL',
          True,
          32,
          16,
          gdal.GDT_Byte,
      ),
      (
          'diff_write_dt',
          128,
          64,
          3,
          gdal.GDT_Byte,
          'PIXEL',
          True,
          32,
          16,
          gdal.GDT_UInt16,
      ),
      (
          'uint16',
          128,
          64,
          3,
          gdal.GDT_UInt16,
          'PIXEL',
          True,
          32,
          16,
          gdal.GDT_UInt16,
      ),
      (
          'non_multiple',
          130,
          65,
          3,
          gdal.GDT_Byte,
          'PIXEL',
          True,
          32,
          16,
          gdal.GDT_Byte,
      ),
      (
          'non_tiled',
          128,
          64,
          3,
          gdal.GDT_Byte,
          'PIXEL',
          False,
          128,
          16,
          gdal.GDT_Byte,
      ),
  )
  def test_dataset_block_cache_bypass_optim(
      self,
      xsize: int,
      ysize: int,
      nbands: int,
      dt: int,
      interleave: str,
      tiled: bool,
      blockxsize: int,
      blockysize: int,
      write_dt: int,
  ) -> None:
    vsi_dir = self._vsimem_dir(f'ds_bypass_{xsize}_{dt}_{tiled}_{write_dt}')
    out_path = f'{vsi_dir}/out.tif'
    np_dt = np.uint8 if dt == gdal.GDT_Byte else np.uint16
    maxval = 255 if dt == gdal.GDT_Byte else 65535
    write_dt_size = gdal.GetDataTypeSize(write_dt) // 8
    options = [
        f'INTERLEAVE={interleave}',
        *(('TILED=YES',) if tiled else ()),
        f'BLOCKXSIZE={blockxsize}',
        f'BLOCKYSIZE={blockysize}',
    ]
    pattern = (
        (np.arange(nbands * xsize * ysize) % maxval)
        .astype(np_dt)
        .reshape(nbands, ysize, xsize)
    )
    zeros = np.zeros((nbands, ysize, xsize), dtype=np_dt)
    cx = blockxsize * 2 if blockxsize < xsize else 0
    cw = blockxsize if blockxsize < xsize else xsize
    px_space = nbands * write_dt_size

    modes = [
        ('normal', cx, blockysize * 3, cw, blockysize, {'buf_type': write_dt}),
        (
            'pixel_interleaved',
            cx,
            blockysize * 3,
            cw,
            blockysize,
            {
                'buf_type': write_dt,
                'buf_pixel_space': px_space,
                'buf_line_space': px_space * cw,
                'buf_band_space': write_dt_size,
            },
        ),
        (
            'reversed_bands',
            cx,
            blockysize,
            cw,
            blockysize,
            {'buf_type': write_dt, 'band_list': [3, 2, 1]},
        ),
        ('whole', 0, 0, xsize, ysize, {'buf_type': write_dt}),
    ]
    with (
        self._exceptions_enabled(),
        gdal.GetDriverByName('MEM').Create(
            '', xsize, ysize, nbands, dt
        ) as mem_ds,
    ):
      for label, xoff, yoff, width, height, kw in modes:
        with self.subTest(mode=label):
          mem_ds.WriteArray(pattern)
          data = mem_ds.ReadRaster(xoff, yoff, width, height, **kw)
          mem_ds.WriteArray(zeros)
          mem_ds.WriteRaster(xoff, yoff, width, height, data, **kw)
          with self.driver.Create(
              out_path, xsize, ysize, nbands, dt, options=options
          ) as ds:
            self.assertEqual(
                ds.GetRasterBand(1).GetMetadataItem(
                    'HAS_BLOCK_CACHE', '_DEBUG_'
                ),
                '0',
            )
            ds.WriteRaster(xoff, yoff, width, height, data, **kw)
            self.assertEqual(
                ds.GetRasterBand(1).GetMetadataItem(
                    'HAS_BLOCK_CACHE', '_DEBUG_'
                ),
                '0',
            )
          with gdal.Open(out_path) as ds:
            self.assertEqual(ds.ReadRaster(), mem_ds.ReadRaster())

  # Upstream: test_tiff_write_dataset_block_cache_bypass_optim_non_triggered
  def test_dataset_block_cache_bypass_non_triggered(self) -> None:
    vsi_dir = self._vsimem_dir('ds_bypass_non_trig')
    out_path = f'{vsi_dir}/out.tif'
    xsize, ysize, nbands, blockx, blocky = 128, 64, 3, 32, 16
    options = [
        'INTERLEAVE=PIXEL',
        'TILED=YES',
        f'BLOCKXSIZE={blockx}',
        f'BLOCKYSIZE={blocky}',
    ]
    full_buf = bytes(nbands * blockx * blocky)
    with self._exceptions_enabled():
      with self.driver.Create(
          out_path, xsize, ysize, nbands, gdal.GDT_Byte, options=options
      ) as ds:
        ds.WriteRaster(0, 0, blockx, blocky, full_buf)
        self.assertEqual(
            ds.GetRasterBand(1).GetMetadataItem('HAS_BLOCK_CACHE', '_DEBUG_'),
            '0',
        )

      cases: list[
          tuple[
              str,
              tuple[object, ...],
              dict[str, object],
              list[str],
              tuple[str, int] | None,
          ]
      ] = [
          ('unaligned_left', (1, 0, blockx, blocky, full_buf), {}, [], None),
          (
              'unaligned_right',
              (0, 0, blockx - 1, blocky, bytes(nbands * (blockx - 1) * blocky)),
              {},
              [],
              None,
          ),
          ('unaligned_top', (0, 1, blockx, blocky, full_buf), {}, [], None),
          (
              'unaligned_bottom',
              (0, 0, blockx, blocky - 1, bytes(nbands * blockx * (blocky - 1))),
              {},
              [],
              None,
          ),
          ('nbits_7', (0, 0, blockx, blocky, full_buf), {}, ['NBITS=7'], None),
          (
              'buf_xsize',
              (0, 0, blockx, blocky, bytes(nbands * (blockx - 1) * blocky)),
              {'buf_xsize': blockx - 1},
              [],
              None,
          ),
          (
              'buf_ysize',
              (0, 0, blockx, blocky, bytes(nbands * blockx * (blocky - 1))),
              {'buf_ysize': blocky - 1},
              [],
              None,
          ),
          (
              'subset_bands',
              (0, 0, blockx, blocky, bytes((nbands - 1) * blockx * blocky)),
              {'band_list': [1, 2], 'buf_ysize': blocky - 1},
              [],
              None,
          ),
      ]
      for b in range(nbands):
        cases.append((
            f'prior_read_b{b}',
            (0, 0, blockx, blocky, full_buf),
            {},
            [],
            ('read', b + 1),
        ))
        cases.append((
            f'prior_fill_b{b}',
            (0, 0, blockx, blocky, full_buf),
            {},
            [],
            ('fill', b + 1),
        ))

      for label, args, kw, extra_opts, pre_op in cases:
        with self.subTest(case=label):
          with self.driver.Create(
              out_path,
              xsize,
              ysize,
              nbands,
              gdal.GDT_Byte,
              options=options + extra_opts,
          ) as ds:
            if pre_op is not None:
              op_name, band_idx = pre_op
              if op_name == 'read':
                ds.GetRasterBand(band_idx).ReadRaster()
              else:
                ds.GetRasterBand(band_idx).Fill(0)
            ds.WriteRaster(*args, **kw)
            self.assertEqual(
                ds.GetRasterBand(1).GetMetadataItem(
                    'HAS_BLOCK_CACHE', '_DEBUG_'
                ),
                '1',
            )

  # Upstream: test_tiff_write_offset_in_GDAL_METADATA_tag_metadata_in_pam
  def test_offset_in_gdal_metadata_tag_and_metadata_in_pam(self) -> None:
    vsi_dir = self._vsimem_dir('offset_md_pam')
    path = f'{vsi_dir}/out.tif'
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with self.driver.Create(path, 1, 1) as ds:
        ds.GetRasterBand(1).SetScale(0.01)
      with gdal.Open(path) as ds:
        ds.GetRasterBand(1).SetMetadataItem('foo', 'bar')
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetRasterBand(1).GetScale(), 0.01)
        self.assertEqual(ds.GetRasterBand(1).GetMetadataItem('foo'), 'bar')

  # Upstream: test_tiff_write_webp_lossless_exact
  def test_webp_lossless_preserves_rgb_with_zero_alpha(self) -> None:
    self.assertTrue(self._check_libtiff_at_least(4, 6, 0))
    vsi_dir = self._vsimem_dir('webp_exact')
    path = f'{vsi_dir}/exact.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path,
          10,
          10,
          4,
          options=[
              'PHOTOMETRIC=RGB',
              'ALPHA=YES',
              'COMPRESS=WEBP',
              'WEBP_LOSSLESS=YES',
          ],
      ) as ds:
        ds.GetRasterBand(1).Fill(1)
        ds.GetRasterBand(2).Fill(2)
        ds.GetRasterBand(3).Fill(3)
        ds.GetRasterBand(4).Fill(0)
      with gdal.Open(path) as ds:
        self.assertEqual(
            [ds.GetRasterBand(i + 1).Checksum() for i in range(4)],
            [100, 200, 300, 0],
        )

  # Upstream: test_tiff_write_copy_mdd
  def test_copy_src_mdd_and_src_mdd_options(self) -> None:
    vsi_dir = self._vsimem_dir('copy_mdd')
    path = f'{vsi_dir}/mdd.tif'
    with (
        self._exceptions_enabled(),
        gdal.GetDriverByName('MEM').Create('', 1, 1) as src_ds,
    ):
      src_ds.SetMetadataItem('FOO', 'BAR')
      src_ds.SetMetadataItem('BAR', 'BAZ', 'OTHER_DOMAIN')
      src_ds.SetMetadataItem('should_not', 'be_copied', 'IMAGE_STRUCTURE')

      with self.driver.CreateCopy(path, src_ds):
        pass
      with gdal.Open(path) as ds:
        self.assertEqual(
            set(ds.GetMetadataDomainList()),
            {'', 'IMAGE_STRUCTURE', 'DERIVED_SUBDATASETS'},
        )
        self.assertEqual(ds.GetMetadata_Dict(), {'FOO': 'BAR'})
        self.assertEqual(ds.GetMetadata_Dict('OTHER_DOMAIN'), {})
        self.assertEqual(
            ds.GetMetadata_Dict('IMAGE_STRUCTURE'), {'INTERLEAVE': 'BAND'}
        )

      for opts, exp_default, exp_other, exp_domains in (
          (['COPY_SRC_MDD=NO'], {}, {}, None),
          (
              ['COPY_SRC_MDD=YES'],
              {'FOO': 'BAR'},
              {'BAR': 'BAZ'},
              {'', 'IMAGE_STRUCTURE', 'DERIVED_SUBDATASETS', 'OTHER_DOMAIN'},
          ),
          (['SRC_MDD=OTHER_DOMAIN'], {}, {'BAR': 'BAZ'}, None),
          (
              ['SRC_MDD=', 'SRC_MDD=OTHER_DOMAIN'],
              {'FOO': 'BAR'},
              {'BAR': 'BAZ'},
              None,
          ),
      ):
        with self.driver.CreateCopy(path, src_ds, options=opts):
          pass
        with gdal.Open(path) as ds:
          self.assertEqual(ds.GetMetadata_Dict(), exp_default)
          self.assertEqual(ds.GetMetadata_Dict('OTHER_DOMAIN'), exp_other)
          if exp_domains is not None:
            self.assertEqual(set(ds.GetMetadataDomainList()), exp_domains)

  # Upstream: test_tiff_write_too_many_gcps
  @parameterized.named_parameters(
      ('without_initial', False),
      ('with_initial', True),
  )
  def test_too_many_gcps_falls_back_to_pam(
      self, with_initial_gcps: bool
  ) -> None:
    vsi_dir = self._vsimem_dir(f'too_many_gcps_{with_initial_gcps}')
    path = f'{vsi_dir}/gcps.tif'
    gcp_count = math.ceil(65535 / 6)
    gcps = [gdal.GCP(0, 1, 2, 3, 4)] * gcp_count
    with (
        self._exceptions_enabled(),
        gdal.config_option('GDAL_PAM_ENABLED', 'YES'),
    ):
      with contextlib.ExitStack() as stack:
        ds = stack.enter_context(self.driver.Create(path, 1, 1))
        if with_initial_gcps:
          self.assertEqual(
              ds.SetGCPs([gdal.GCP(0, 1, 2, 3, 4)] * 10, None), gdal.CE_None
          )
          stack.close()
          ds = stack.enter_context(gdal.Open(path, gdal.GA_Update))
        with self._capture_errors() as warnings:
          self.assertEqual(ds.SetGCPs(gcps, None), gdal.CE_None)
        self.assertTrue(
            any(
                f'Trying to write {gcp_count} GCPs' in msg
                and 'Falling back to writing them to PAM' in msg
                for _, _, msg in warnings
            ),
            warnings,
        )

      self.assertIsNotNone(gdal.VSIStatL(f'{path}.aux.xml'))
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetGCPCount(), gcp_count)
      gdal.Unlink(f'{path}.aux.xml')
      with gdal.Open(path) as ds:
        self.assertEqual(ds.GetGCPCount(), 0)

  # Upstream: test_tiff_write_colormap_256_mult_factor
  def test_colormap_256_multiplier_autoguess_and_override(self) -> None:
    vsi_dir = self._vsimem_dir('cmap_256')
    path = f'{vsi_dir}/cmap.tif'
    with self._exceptions_enabled():
      with self.driver.Create(
          path, 1, 1, 1, gdal.GDT_Byte, ['COLOR_TABLE_MULTIPLIER=256']
      ) as ds:
        band = ds.GetRasterBand(1)
        band.SetRasterColorInterpretation(gdal.GCI_PaletteIndex)
        ct = gdal.ColorTable()
        ct.SetColorEntry(0, (0, 0, 0, 255))
        ct.SetColorEntry(1, (1, 2, 3, 255))
        ct.SetColorEntry(2, (255, 255, 255, 255))
        band.SetRasterColorTable(ct)

      with gdal.Open(path) as ds:
        ct = ds.GetRasterBand(1).GetRasterColorTable()
        self.assertEqual(ct.GetColorEntry(0), (0, 0, 0, 255))
        self.assertEqual(ct.GetColorEntry(1), (1, 2, 3, 255))
        self.assertEqual(ct.GetColorEntry(2), (255, 255, 255, 255))

      with gdal.OpenEx(path, open_options=['COLOR_TABLE_MULTIPLIER=257']) as ds:
        ct = ds.GetRasterBand(1).GetRasterColorTable()
        self.assertEqual(ct.GetColorEntry(0), (0, 0, 0, 255))
        self.assertEqual(ct.GetColorEntry(1), (0, 1, 2, 255))
        self.assertEqual(ct.GetColorEntry(2), (254, 254, 254, 255))

  # Upstream: test_tiff_write_too_large_jpeg, test_tiff_write_too_large_webp
  @parameterized.named_parameters(
      (
          'jpeg_width',
          65501,
          1,
          ['COMPRESS=JPEG'],
          'COMPRESS=JPEG is only compatible of un-tiled images whose width is '
          + 'lesser or equal to 65500 pixels',
      ),
      (
          'jpeg_strip_blocky',
          1,
          65501,
          ['COMPRESS=JPEG', 'BLOCKYSIZE=65501'],
          'COMPRESS=JPEG is only compatible of images whose BLOCKYSIZE is '
          + 'lesser or equal to 65500 pixels',
      ),
      (
          'jpeg_tile_blockx',
          1,
          1,
          ['COMPRESS=JPEG', 'TILED=YES', 'BLOCKXSIZE=65536'],
          'COMPRESS=JPEG is only compatible of tiled images whose BLOCKXSIZE '
          + 'is lesser or equal to 65500 pixels',
      ),
      (
          'jpeg_tile_blocky',
          1,
          1,
          ['COMPRESS=JPEG', 'TILED=YES', 'BLOCKYSIZE=65536'],
          'COMPRESS=JPEG is only compatible of images whose BLOCKYSIZE is '
          + 'lesser or equal to 65500 pixels',
      ),
      (
          'webp_width',
          16384,
          1,
          ['COMPRESS=WEBP'],
          'COMPRESS=WEBP is only compatible of un-tiled images whose width is '
          + 'lesser or equal to 16383 pixels',
      ),
      (
          'webp_strip_blocky',
          1,
          16384,
          ['COMPRESS=WEBP', 'BLOCKYSIZE=16384'],
          'COMPRESS=WEBP is only compatible of images whose BLOCKYSIZE is '
          + 'lesser or equal to 16383 pixels',
      ),
      (
          'webp_tile_blockx',
          1,
          1,
          ['COMPRESS=WEBP', 'TILED=YES', 'BLOCKXSIZE=16384'],
          'COMPRESS=WEBP is only compatible of tiled images whose BLOCKXSIZE '
          + 'is lesser or equal to 16383 pixels',
      ),
      (
          'webp_tile_blocky',
          1,
          1,
          ['COMPRESS=WEBP', 'TILED=YES', 'BLOCKYSIZE=16384'],
          'COMPRESS=WEBP is only compatible of images whose BLOCKYSIZE is '
          + 'lesser or equal to 16383 pixels',
      ),
  )
  def test_too_large_jpeg_or_webp_fails(
      self, xsize: int, ysize: int, options: list[str], expected_msg: str
  ) -> None:
    vsi_dir = self._vsimem_dir(self.id().rsplit('.', 1)[-1])
    with self._exceptions_enabled(), gdal.quiet_errors():
      with self.assertRaisesRegex(RuntimeError, expected_msg):
        self.driver.Create(f'{vsi_dir}/out.tif', xsize, ysize, options=options)

  # Upstream: test_tiff_write_band_IMAGERY
  def test_band_imagery_metadata_domain(self) -> None:
    vsi_dir = self._vsimem_dir('band_imagery')
    p1 = f'{vsi_dir}/m1.tif'
    p2 = f'{vsi_dir}/m2.tif'
    with self._exceptions_enabled():
      with self.driver.Create(p1, 1, 1) as ds:
        ds.GetRasterBand(1).SetMetadataItem('foo', 'bar', 'IMAGERY')
      with gdal.Open(p1) as ds:
        band = ds.GetRasterBand(1)
        self.assertEqual(band.GetMetadataDomainList(), ['IMAGERY'])
        self.assertEqual(band.GetMetadataItem('foo', 'IMAGERY'), 'bar')
        self.assertEqual(band.GetMetadata_Dict('IMAGERY'), {'foo': 'bar'})

        for opts, exp_dict, exp_none in (
            ([], {'foo': 'bar'}, False),
            (['COPY_SRC_MDD=YES'], {'foo': 'bar'}, False),
            (['COPY_SRC_MDD=NO'], {}, True),
            (['SRC_MDD=not_existing'], {}, True),
            (
                ['SRC_MDD=not_existing', 'SRC_MDD=IMAGERY'],
                {'foo': 'bar'},
                False,
            ),
        ):
          with self.driver.CreateCopy(p2, ds, options=opts):
            pass
          with gdal.Open(p2) as out_ds:
            out_band = out_ds.GetRasterBand(1)
            self.assertEqual(out_band.GetMetadata_Dict('IMAGERY'), exp_dict)
            if exp_none:
              self.assertIsNone(out_band.GetMetadataDomainList())

  # Upstream: test_tiff_write_check_golden_file
  @parameterized.named_parameters(
      ('byte_le', 'gtiff/byte_little_endian_golden.tif', []),
      ('uint16_le', 'gtiff/uint16_little_endian_golden.tif', []),
      ('float32_le', 'gtiff/float32_little_endian_golden.tif', []),
      (
          'byte_le_tiled_lzw',
          'gtiff/byte_little_endian_tiled_lzw_golden.tif',
          ['TILED=YES', 'BLOCKXSIZE=16', 'BLOCKYSIZE=16', 'COMPRESS=LZW'],
      ),
  )
  def test_check_golden_file(
      self, rel_src: str, creation_options: list[str]
  ) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    src_path = pathlib.Path(gcore_util.GetTestFilePath(rel_src))
    out_path = tmpdir / 'out.tif'
    with self._exceptions_enabled(), gdal.Open(str(src_path)) as src_ds:
      with self.driver.CreateCopy(
          str(out_path),
          src_ds,
          options=['ENDIANNESS=LITTLE', *creation_options],
      ):
        pass
    self.assertEqual(out_path.stat().st_size, src_path.stat().st_size)
    self.assertEqual(out_path.read_bytes(), src_path.read_bytes())

  # Upstream: test_tiff_write_preserve_ALPHA_PREMULTIPLIED_on_copy
  def test_preserve_alpha_premultiplied_on_copy(self) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    src_path = str(tmpdir / 'src.tif')
    out_path = str(tmpdir / 'out.tif')
    with self._exceptions_enabled():
      with self.driver.Create(
          src_path, 1, 1, 4, options=['ALPHA=PREMULTIPLIED', 'PROFILE=BASELINE']
      ):
        pass
      self.assertIsNone(gdal.VSIStatL(f'{src_path}.aux.xml'))
      with gdal.Open(src_path) as src_ds:
        self.assertEqual(
            src_ds.GetRasterBand(4).GetMetadataItem('ALPHA', 'IMAGE_STRUCTURE'),
            'PREMULTIPLIED',
        )
        with self.driver.CreateCopy(
            out_path, src_ds, options=['PROFILE=BASELINE']
        ):
          pass
      with gdal.Open(out_path) as out_ds:
        self.assertEqual(
            out_ds.GetRasterBand(4).GetMetadataItem('ALPHA', 'IMAGE_STRUCTURE'),
            'PREMULTIPLIED',
        )

  # Upstream: test_tiff_write_float32_predictor_3_endianness
  def test_float32_predictor_3_inverted_endianness(self) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    out_path = str(tmpdir / 'out.tif')
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('float32.tif')) as src_ds:
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=['COMPRESS=LZW', 'ENDIANNESS=INVERTED', 'PREDICTOR=3'],
        ):
          pass
      with gdal.Open(out_path) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  # Upstream: test_tiff_write_warn_ignore_predictor_option
  def test_warn_ignore_predictor_option_when_uncompressed(self) -> None:
    vsi_dir = self._vsimem_dir('warn_pred')
    with self._exceptions_enabled(), self._capture_errors() as warnings:
      with self.driver.Create(
          f'{vsi_dir}/out.tif', 1, 1, options=['PREDICTOR=2']
      ):
        pass
    self.assertTrue(
        any('PREDICTOR option is ignored' in msg for _, _, msg in warnings),
        warnings,
    )

  # Upstream: test_tiff_write_interleave_tile
  @parameterized.named_parameters(
      ('copy_ovr_yes', 'YES'),
      ('copy_ovr_no', 'NO'),
  )
  def test_interleave_tile_layout_and_offsets(
      self, copy_src_overviews: str
  ) -> None:
    vsi_dir = self._vsimem_dir(f'interleave_tile_{copy_src_overviews}')
    out_path = f'{vsi_dir}/out.tif'
    with self._exceptions_enabled():
      with gdal.Open(gcore_util.GetTestFilePath('rgbsmall.tif')) as src_ds:
        with self.driver.CreateCopy(
            out_path,
            src_ds,
            options=[
                '@TILE_INTERLEAVE=YES',
                'TILED=YES',
                'BLOCKXSIZE=32',
                'BLOCKYSIZE=32',
                f'COPY_SRC_OVERVIEWS={copy_src_overviews}',
            ],
        ) as ds:
          self.assertEqual(
              ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'), 'TILE'
          )
      with gdal.Open(out_path) as ds:
        self.assertEqual(
            ds.GetMetadataItem('INTERLEAVE', 'IMAGE_STRUCTURE'), 'TILE'
        )
        self.assertEqual(
            [ds.GetRasterBand(b + 1).Checksum() for b in range(3)],
            [21212, 21053, 21349],
        )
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

  # Upstream: multi_band_interleaved_predictor_3,
  # 5_bands_interleaved_predictor_2
  def test_pixel_interleaved_multi_band_predictors(self) -> None:
    vsi_dir = self._vsimem_dir('px_interleaved_pred')
    with self._exceptions_enabled():
      f32_path = f'{vsi_dir}/pred3.tif'
      f32_ref = struct.pack('f' * 8, 1.5, -3.5, 4.5, -2.5, 10, -20, 30, -40)
      with self.driver.Create(
          f32_path,
          4,
          1,
          2,
          gdal.GDT_Float32,
          options=['INTERLEAVE=PIXEL', 'PREDICTOR=3', 'COMPRESS=LZW'],
      ) as ds:
        ds.WriteRaster(0, 0, 4, 1, f32_ref)
      with gdal.Open(f32_path) as ds:
        self.assertEqual(ds.ReadRaster(), f32_ref)

      b5_path = f'{vsi_dir}/pred2_5b.tif'
      b5_ref = struct.pack('B' * 10, 1, 5, 3, 2, 4, 9, 6, 8, 0, 7)
      with self.driver.Create(
          b5_path,
          2,
          1,
          5,
          gdal.GDT_Byte,
          options=['INTERLEAVE=PIXEL', 'PREDICTOR=2', 'COMPRESS=LZW'],
      ) as ds:
        ds.WriteRaster(0, 0, 2, 1, b5_ref)
      with gdal.Open(b5_path) as ds:
        self.assertEqual(ds.ReadRaster(), b5_ref)

  # Upstream: create_copy_only_visible_at_close_time*, create_*suppress*, vsimem
  # Note: Windows \\?\ prefix variant (win32_specific) is not applicable on
  # Linux.
  def test_only_visible_at_close_time_and_suppress_asap(self) -> None:
    tmpdir = pathlib.Path(self.create_tempdir().full_path)
    byte_path = str(
        pathlib.Path(gcore_util.GetTestFilePath('byte.tif')).resolve()
    )
    vsi_dir = self._vsimem_dir('close_visibility')

    with self._exceptions_enabled():
      self.assertEqual(
          self.driver.GetMetadataItem(
              gdal.DCAP_CREATE_ONLY_VISIBLE_AT_CLOSE_TIME
          ),
          'YES',
      )

      # CreateCopy POSIX path with callback check.
      out1 = str(tmpdir / 'cc_close.tif')
      seen_missing: list[bool] = []

      def vis_cb(pct: float, unused_msg: str, unused_data: object) -> int:
        if pct < 1:
          seen_missing.append(gdal.VSIStatL(out1) is None)
        return 1

      with gdal.Open(byte_path) as src_ds:
        with self.driver.CreateCopy(
            out1,
            src_ds,
            options=['@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME=YES'],
            callback=vis_cb,
        ):
          pass
      self.assertNotEmpty(seen_missing)
      self.assertTrue(all(seen_missing))
      with gdal.Open(out1) as ds:
        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

      # Relative path CreateCopy + Create with suppress-on-close.
      rel_dir = tmpdir / 'rel_sub'
      rel_dir.mkdir()
      with contextlib.chdir(tmpdir):
        rel_out = 'rel_sub/tmp.tif'
        with gdal.Open(byte_path) as src_ds:
          with self.driver.CreateCopy(
              rel_out,
              src_ds,
              options=['@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME=YES'],
          ):
            self.assertIsNone(gdal.VSIStatL(rel_out))
        self.assertIsNotNone(gdal.VSIStatL(rel_out))
        with gdal.Open(rel_out) as ds:
          self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
        gdal.Unlink(rel_out)

        sup_rel = 'rel_sub/sup.tif'
        with self.driver.Create(
            sup_rel,
            1,
            1,
            options=['@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME=YES'],
        ) as ds:
          self.assertIsNone(gdal.VSIStatL(sup_rel))
          ds.MarkSuppressOnClose()
          self.assertIsNone(gdal.VSIStatL(sup_rel))
        self.assertIsNone(gdal.VSIStatL(sup_rel))

      # @SUPPRESS_ASAP=YES
      out_sup = str(tmpdir / 'suppress_asap.tif')
      seen_sup_missing: list[bool] = []

      def sup_cb(
          unused_pct: float, unused_msg: str, unused_data: object
      ) -> int:
        seen_sup_missing.append(gdal.VSIStatL(out_sup) is None)
        return 1

      with gdal.Open(byte_path) as src_ds:
        with self.driver.CreateCopy(
            out_sup,
            src_ds,
            options=['@SUPPRESS_ASAP=YES'],
            callback=sup_cb,
        ) as ds:
          self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
      self.assertNotEmpty(seen_sup_missing)
      self.assertTrue(all(seen_sup_missing))
      self.assertIsNone(gdal.VSIStatL(out_sup))

      # MarkSuppressOnClose normal Create
      out_mark = str(tmpdir / 'mark_sup.tif')
      with self.driver.Create(out_mark, 1, 1) as ds:
        self.assertIsNotNone(gdal.VSIStatL(out_mark))
        ds.MarkSuppressOnClose()
        self.assertIsNotNone(gdal.VSIStatL(out_mark))
      self.assertIsNone(gdal.VSIStatL(out_mark))

      # MarkSuppressOnClose + CREATE_ONLY_VISIBLE_AT_CLOSE_TIME (POSIX & vsimem)
      for target in (str(tmpdir / 'both.tif'), f'{vsi_dir}/both.tif'):
        ds = self.driver.Create(
            target, 1, 1, options=['@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME=YES']
        )
        try:
          self.assertIsNone(gdal.VSIStatL(target))
          ds.MarkSuppressOnClose()
          self.assertIsNone(gdal.VSIStatL(target))
        finally:
          ds.Close()
        self.assertIsNone(gdal.VSIStatL(target))

      # CREATE_ONLY_VISIBLE_AT_CLOSE_TIME in /vsimem/
      vsi_vis = f'{vsi_dir}/vis.tif'
      ds = self.driver.Create(
          vsi_vis, 1, 1, options=['@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME=YES']
      )
      try:
        self.assertIsNone(gdal.VSIStatL(vsi_vis))
      finally:
        ds.Close()
      self.assertIsNotNone(gdal.VSIStatL(vsi_vis))

  # Upstream: test_tiff_write_create_mask_band_and_set_color_interp
  def test_create_mask_band_and_set_color_interp(self) -> None:
    vsi_dir = self._vsimem_dir('mask_set_ci')
    out_path = f'{vsi_dir}/mask_ci.tif'
    with self._exceptions_enabled():
      with self.driver.Create(out_path, 1, 1) as ds:
        band = ds.GetRasterBand(1)
        band.CreateMaskBand(gdal.GMF_PER_DATASET)
        mask_band = band.GetMaskBand()
        mask_band.SetColorInterpretation(gdal.GCI_RedBand)
        mask_band.SetColorInterpretation(gdal.GCI_Undefined)
        mask_band.SetMetadataItem('foo', 'bar')
        mask_band.SetNoDataValue(0)
      with gdal.Open(out_path) as ds:
        mask = ds.GetRasterBand(1).GetMaskBand()
        self.assertEqual(mask.GetMetadataItem('foo'), 'bar')
        self.assertEqual(mask.GetNoDataValue(), 0)

  # Upstream: test_tiff_write_rat
  @parameterized.named_parameters(
      ('internal', None),
      ('to_pam', 'YES'),
  )
  def test_raster_attribute_table_support(
      self, write_to_pam: str | None
  ) -> None:
    vsi_dir = self._vsimem_dir(f'rat_{write_to_pam}')
    p1 = f'{vsi_dir}/rat1.tif'
    p2 = f'{vsi_dir}/rat2.tif'
    pam_val = 'YES' if write_to_pam else 'NO'
    with (
        self._exceptions_enabled(),
        gdal.config_options({
            'GTIFF_WRITE_RAT_TO_PAM': write_to_pam,
            'GDAL_PAM_ENABLED': pam_val,
        }),
    ):
      rat = gdal.RasterAttributeTable()
      rat.CreateColumn('VALUE_INT', gdal.GFT_Integer, gdal.GFU_Generic)
      rat.CreateColumn('VALUE_REAL', gdal.GFT_Real, gdal.GFU_Generic)
      rat.CreateColumn('VALUE_STRING', gdal.GFT_String, gdal.GFU_Generic)
      rat.CreateColumn('VALUE_BOOL', gdal.GFT_Boolean, gdal.GFU_Generic)
      rat.CreateColumn('VALUE_DATETIME', gdal.GFT_DateTime, gdal.GFU_Generic)
      rat.CreateColumn(
          'VALUE_WKBGEOMETRY', gdal.GFT_WKBGeometry, gdal.GFU_Generic
      )
      rat.SetValueAsInt(0, 0, 123)
      rat.SetValueAsDouble(0, 1, 45.5)
      rat.SetValueAsString(0, 2, 'str')
      rat.SetValueAsBoolean(0, 3, True)
      rat.SetValueAsString(0, 4, '2025-12-31T23:58:59.500+01:15')
      rat.SetValueAsString(0, 5, 'POINT (1.0 2)')

      with self.driver.Create(p1, 1, 1) as ds:
        ds.GetRasterBand(1).SetDefaultRAT(rat)
        self.assertEqual(
            ds.GetRasterBand(1).GetDefaultRAT().GetColumnCount(),
            rat.GetColumnCount(),
        )

      if write_to_pam:
        self.assertIsNotNone(gdal.VSIStatL(f'{p1}.aux.xml'))
      else:
        self.assertIsNone(gdal.VSIStatL(f'{p1}.aux.xml'))

      with gdal.Open(p1) as src_ds, self.driver.CreateCopy(p2, src_ds):
        pass
      if write_to_pam:
        self.assertIsNotNone(gdal.VSIStatL(f'{p2}.aux.xml'))
      else:
        self.assertIsNone(gdal.VSIStatL(f'{p2}.aux.xml'))

      with gdal.Open(p2) as ds:
        got = ds.GetRasterBand(1).GetDefaultRAT()
        self.assertIsNotNone(got)
        self.assertEqual(got.GetColumnCount(), rat.GetColumnCount())
        self.assertEqual(got.GetTypeOfCol(0), gdal.GFT_Integer)
        self.assertEqual(got.GetTypeOfCol(1), gdal.GFT_Real)
        self.assertEqual(got.GetTypeOfCol(2), gdal.GFT_String)
        self.assertEqual(got.GetTypeOfCol(3), gdal.GFT_Boolean)
        self.assertEqual(got.GetTypeOfCol(4), gdal.GFT_DateTime)
        self.assertEqual(got.GetTypeOfCol(5), gdal.GFT_WKBGeometry)
        self.assertEqual(got.GetValueAsInt(0, 0), 123)
        self.assertEqual(got.GetValueAsDouble(0, 1), 45.5)
        self.assertEqual(got.GetValueAsString(0, 2), 'str')
        self.assertTrue(got.GetValueAsBoolean(0, 3))
        self.assertEqual(
            got.GetValueAsString(0, 4), '2025-12-31T23:58:59.500+01:15'
        )
        self.assertEqual(got.GetValueAsString(0, 5), 'POINT (1 2)')


if __name__ == '__main__':
  googletest.main()
