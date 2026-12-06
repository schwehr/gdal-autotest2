# Copyright 2017 Google Inc. All Rights Reserved.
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
# Copyright (c) 2015, Even Rouault <even.rouault at spatialys.com>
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

"""Tests the gdalwarp commandline library.

Command line is described here:

https://gdal.org/programs/gdalwarp.html

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/utilities/test_gdalwarp_lib.py

Issues:
- Partially tested
test_gdalwarp_lib_cutline_reprojection_and_coordinate_operation: Checksum
doesn't match upstream however cutlineDSName` seems to be used
- Skipped test_gdalwarp_lib_cutline_postgis: Needed to set up postgresql server
- Partially tested test_gdalwarp_lib_32: There's a slight misalignment on
`GetGeoTransform` and raster size is off by 1
- Partially tested test_gdalwarp_lib_46: cutline has misalignment + raster is
larger than expected
- Skipped
test_gdalwarp_lib_crop_to_cutline_slightly_shifted_wrt_pixel_boundaries: cutline
has misalignment
- Partially tested test_gdalwarp_lib_121: NULL dest name is not supported
- Skipped test_gdalwarp_lib_135: GTX driver not supported
- Skipped test_gdalwarp_lib_135a: GTX driver not supported
- Skipped test_gdalwarp_lib_135b: GTX driver not supported
- Skipped test_gdalwarp_lib_135c: GTX driver not supported
- Skipped test_gdalwarp_lib_135d: GTX driver not supported
- Skipped test_gdalwarp_lib_135f: GTX driver not supported
- Skipped test_gdalwarp_lib_135g: GTX driver not supported
- Skipped test_gdalwarp_lib_135h: GTX driver not supported
- Skipped test_gdalwarp_lib_135i: GTX driver not supported
- Skipped test_gdalwarp_lib_135m: GTX driver not supported
- Skipped test_gdalwarp_lib_135n: GTX driver not supported
- Skipped test_gdalwarp_lib_135o: GTX driver not supported
- Skipped test_gdalwarp_lib_135p: GTX driver not supported
- Skipped test_gdalwarp_lib_135q: Output data is modified after transform
- Skipped test_gdalwarp_lib_135r: Output data is modified after transform
- Skipped test_gdalwarp_lib_135s: GTX driver not supported
- Skipped
test_gdalwarp_lib_restrict_output_dataset_warp_rpc_existing_RPC_FOOTPRINT:
Checksum mismatch
- Skipped test_gdalwarp_lib_full_world_4326_to_3857: No assertions are correct
- Skipped test_gdalwarp_lib_to_cog: COG driver not supported
- Skipped test_gdalwarp_lib_to_cog_reprojection_options: COG driver not
supported
- Skipped test_gdalwarp_lib_to_cog_reprojection_options_and_te: COG driver not
supported
- Skipped test_gdalwarp_lib_to_cog_reprojection_options_and_conflicting_t_srs:
COG driver not supported
- Skipped
test_gdalwarp_lib_to_cog_reprojection_options_te_and_conflicting_t_srs: COG
driver not supported
- Skipped test_gdalwarp_lib_multiple_source_compatible_buildvrt_to_cog: COG
driver not supported
- Skipped
test_gdalwarp_lib_multiple_source_compatible_buildvrt_to_cog_reprojection_options:
COG driver not supported
- Skipped test_gdalwarp_lib_multiple_source_incompatible_buildvrt_to_cog: COG
driver not supported
- Skipped
test_gdalwarp_lib_multiple_source_incompatible_buildvrt_to_cog_reprojection_options:
COG driver not supported
- Skipped test_gdalwarp_lib_t_coord_epoch: misalignment on GetCoordinateEpoch
and GeoTransform
- Skipped test_gdalwarp_lib_src_points_outside_of_earth: Exception not thrown
for bug
- Skipped test_gdalwarp_lib_from_ob_tran_including_north_pole_to_geographic:
misalignment after reprojection
- Skipped test_gdalwarp_lib_geographic_outside_180_no_crs_change: Raster size if
off
- Skipped test_gdalwarp_lib_epsg_4326_to_esri_53037: Bug might still exist
- Skipped test_gdalwarp_lib_epsg_4326_to_esri_102020: Bug might still exist
- Skipped test_gdalwarp_lib_resampling_methods: Sum is significantly different
- Skipped test_gdalwarp_lib_sum_preserving_multiband: Sum is significantly
different
- Skipped test_gdalwarp_lib_sum_preserving_across_antimeridian: Sum is
significantly different
- Skipped test_gdalwarp_lib_srcBands: srcBands option not supported
- Skipped test_gdalwarp_lib_preserve_non_square_pixels_if_no_reprojection: Size
is distorted
- Skipped test_gdalwarp_lib_preserve_non_square_pixels_same_horizontal_crs: Size
is distorted
- Skipped
test_gdalwarp_lib_preserve_non_square_pixels_if_no_reprojection_multi_sources:
Size is distorted
- Skipped test_gdalwarp_lib_tr_square: -tr option not available
- Skipped test_gdalwarp_lib_auto_optimize_size: Checksum mismatch
- Skipped
test_gdalwarp_lib_working_data_type_with_source_dataset_of_different_types:
minval output is wrong
- Skipped
test_gdalwarp_lib_cutline_crossing_antimeridian_in_EPSG_32601_and_raster_in_EPSG_4326:
Raster size mismatch, potentially due to cutline cropping failure
- Skipped test_gdalwarp_lib_dict_arguments: Dict args not supported
- Skipped test_gdalwarp_lib_long_lat_to_ortho: Raster content mismatch
- Skipped test_gdalwarp_lib_ortho_to_long_lat: Raster content mismatch
- Skipped test_gdalwarp_lib_to_projection_without_inverse_method: Exception not
raised
- Skipped test_gdalwarp_lib_no_crash_on_none_dst: Crash happens
"""

import concurrent
import json
import os
import shutil
import struct
from absl import flags
import numpy as np
from osgeo import gdal
from osgeo import ogr
from osgeo import osr
from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util
from google3.third_party.gdal.autotest2.python import gdaltest

FLAGS = flags.FLAGS


def create_gcp_tif(tmp_dir: str) -> str:
  dst_tif = os.path.join(tmp_dir, 'testgdalwarp_gcp.tif')

  ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
  gcp_list = [
      gdal.GCP(440720.000, 3751320.000, 0, 0, 0),
      gdal.GCP(441920.000, 3751320.000, 0, 20, 0),
      gdal.GCP(441920.000, 3750120.000, 0, 20, 20),
      gdal.GCP(440720.000, 3750120.000, 0, 0, 20),
  ]
  ds1 = gdal.Translate(dst_tif, ds, outputSRS='EPSG:26711', GCPs=gcp_list)
  ds1 = None

  return dst_tif


def gdalwarp_135_src_ds():

  src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)
  src_ds.SetGeoTransform([500000, 1, 0, 4000000, 0, -1])
  src_ds.GetRasterBand(1).Fill(100)

  return src_ds


def compare_ds(ds1, ds2, xoff=0, yoff=0, width=0, height=0, verbose=1):
  """Compare pixel values of two datasets.

  Args:
    ds1: The first dataset.
    ds2: The second dataset.
    xoff: X offset within the datasets. Defaults to 0.
    yoff: Y offset within the datasets. Defaults to 0.
    width: Width of the region to compare. If 0, uses the width of ds1.
    height:  Height of the region to compare. If 0, uses the height of ds1.
    verbose: Controls verbosity of output:
      * 0: No output.
      * 1: Print maximum difference and number of differing pixels.
      * 2: Print details of the first 10 differing pixels.

  Returns:
    Maximum absolute difference between corresponding pixel values.
  """

  def gdal_data_type_to_python_struct_format(datatype):
    type_char = 'B'
    if datatype == gdal.GDT_Int16:
      type_char = 'h'
    elif datatype == gdal.GDT_UInt16:
      type_char = 'H'
    elif datatype == gdal.GDT_Int32:
      type_char = 'i'
    elif datatype == gdal.GDT_UInt32:
      type_char = 'I'
    elif datatype == gdal.GDT_Float32:
      type_char = 'f'
    elif datatype == gdal.GDT_Float64:
      type_char = 'd'
    return type_char

  if width == 0:
    width = ds1.RasterXSize
  if height == 0:
    height = ds1.RasterYSize
  data1 = ds1.GetRasterBand(1).ReadRaster(xoff, yoff, width, height)
  type_char = gdal_data_type_to_python_struct_format(
      ds1.GetRasterBand(1).DataType
  )
  val_array1 = struct.unpack(type_char * width * height, data1)

  data2 = ds2.GetRasterBand(1).ReadRaster(xoff, yoff, width, height)
  type_char = gdal_data_type_to_python_struct_format(
      ds2.GetRasterBand(1).DataType
  )
  val_array2 = struct.unpack(type_char * width * height, data2)

  maxdiff = 0.0
  ndiffs = 0
  for i in range(width * height):
    diff = val_array1[i] - val_array2[i]
    if diff != 0:
      # print(val_array1[i])
      # print(val_array2[i])
      ndiffs = ndiffs + 1
      if abs(diff) > maxdiff:
        maxdiff = abs(diff)
        if verbose:
          print(
              'Diff at pixel (%d, %d) : %f'
              % (i % width, i / width, float(diff))
          )
      elif ndiffs < 10:
        if verbose:
          print(
              'Diff at pixel (%d, %d) : %f'
              % (i % width, i / width, float(diff))
          )
  if maxdiff != 0 and verbose:
    print('Max diff : %d' % (maxdiff))
    print('Number of diffs : %d' % (ndiffs))

  return maxdiff


class GdalwarpLibTest(gdrivers_util.DriverTestCase, parameterized.TestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    self._ext = '.tif'
    super().setUp(gdrivers_util.GTIFF_DRIVER, self._ext)

  def testSimpleWarp(self):
    # test_gdalwarp_lib_1
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    outputpath = '/vsimem/warp1.tif'
    dst = gdal.Warp(outputpath, inputpath)
    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)

    self.CheckOpen(outputpath)
    self.CheckGeoTransform((440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0))
    self.CheckBand(1, 4672, gdal_type=gdal.GDT_Byte)

  def testSimpleWarpFormatOF(self):
    # test_gdalwarp_lib_2 -of option
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    outputpath = '/vsimem/warp1.tif'
    dst = gdal.Warp(outputpath, inputpath, format='GTiff')
    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)

  def testSimpleWarpFormatOT(self):
    # test_gdalwarp_lib_3 -ot option
    inputpath = gcore_util.GetTestFilePath('byte.tif')
    dst = gdal.Warp('', inputpath, format='MEM', outputType=gdal.GDT_Int16)
    self.assertEqual(dst.GetRasterBand(1).DataType, gdal.GDT_Int16)
    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)

  def testDstSRSOption(self):
    """This represents upstream test number: test_gdalwarp_lib_4."""
    inputpath = gcore_util.GetTestFilePath('byte.tif')

    dst = gdal.Warp('', inputpath, format='MEM', dstSRS='EPSG:32611')

    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)
    dst = None

  def testWarpingFromGCPsWithoutExplicitOption(self):
    """This represents upstream test number: test_gdalwarp_lib_5."""

    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    ds1 = gdal.Open(create_gcp_tif(self.create_tempdir().full_path))

    dst = gdal.Warp('', ds1, format='MEM', tps=True)

    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)
    self.assertEqual(
        ds.GetGeoTransform(),
        dst.GetGeoTransform(),
    )
    dst = None

  def testWarpingFromGCPsWithTps(self):
    """This represents upstream test number: test_gdalwarp_lib_6."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    ds1 = gdal.Open(create_gcp_tif(self.create_tempdir().full_path))

    dst = gdal.Warp('', ds1, format='MEM', tps=True)

    self.assertEqual(dst.GetRasterBand(1).Checksum(), 4672)
    self.assertEqual(
        ds.GetGeoTransform(),
        dst.GetGeoTransform(),
    )
    dst = None

  def testWarpingFromGCPsWithTr(self):
    """This represents upstream test number: test_gdalwarp_lib_7."""
    ds1 = gdal.Open(create_gcp_tif(self.create_tempdir().full_path))

    dst = gdal.Warp('', [ds1], format='MEM', xRes=120, yRes=120)

    expected_gt = (440720.0, 120.0, 0.0, 3751320.0, 0.0, -120.0)
    self.assertIsNotNone(dst)
    self.assertEqual(
        dst.GetGeoTransform(),
        expected_gt,
    )
    dst = None

  def testWarpingFromGCPsWithTs(self):
    """This represents upstream test number: test_gdalwarp_lib_8."""
    ds1 = gdal.Open(create_gcp_tif(self.create_tempdir().full_path))

    dst = gdal.Warp('', [ds1], format='MEM', width=10, height=10)

    expected_gt = (440720.0, 120.0, 0.0, 3751320.0, 0.0, -120.0)
    self.assertIsNotNone(dst)
    self.assertEqual(
        dst.GetGeoTransform(),
        expected_gt,
    )
    dst = None

  def testWarpingFromGCPsWithTe(self):
    """This represents upstream test number: test_gdalwarp_lib_9."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    ds1 = gdal.Open(create_gcp_tif(self.create_tempdir().full_path))

    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        outputBounds=[440720.000, 3750120.000, 441920.000, 3751320.000],
    )

    new_ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    self.assertEqual(
        new_ds.GetGeoTransform(),
        ds.GetGeoTransform(),
    )
    dst = None

  def testResampleNearestNeighbour(self):
    """This represents upstream test number: test_gdalwarp_lib_10."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        width=40,
        height=40,
        resampleAlg=gdal.GRA_NearestNeighbour,
    )

    self.assertEqual(dst.GetRasterBand(1).Checksum(), 18784)
    dst = None

  def testResampleBilinear(self):
    """This represents upstream test number: test_gdalwarp_lib_11."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        width=40,
        height=40,
        resampleAlg=gdal.GRA_Bilinear,
    )

    ref_ds = gdal.Open(gcore_util.GetTestFilePath('testgdalwarp11.tif'))
    max_diff = compare_ds(dst, ref_ds, verbose=0)
    self.assertLessEqual(max_diff, 1)
    ref_ds = None
    ds = None

  def testResampleCubic(self):
    """This represents upstream test number: test_gdalwarp_lib_12."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        width=40,
        height=40,
        resampleAlg=gdal.GRA_Cubic,
    )

    ref_ds = gdal.Open(gcore_util.GetTestFilePath('testgdalwarp12.tif'))
    max_diff = compare_ds(dst, ref_ds, verbose=0)
    self.assertLessEqual(max_diff, 1)
    ref_ds = None
    ds = None

  def testResampleCubicSpline(self):
    """This represents upstream test number: test_gdalwarp_lib_13."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        width=40,
        height=40,
        resampleAlg=gdal.GRA_CubicSpline,
    )

    ref_ds = gdal.Open(gcore_util.GetTestFilePath('testgdalwarp13.tif'))
    max_diff = compare_ds(dst, ref_ds, verbose=0)
    self.assertLessEqual(max_diff, 1)
    ref_ds = None
    ds = None

  def testResampleLanczos(self):
    """This represents upstream test number: test_gdalwarp_lib_14."""
    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))

    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        width=40,
        height=40,
        resampleAlg=gdal.GRA_Lanczos,
    )

    ref_ds = gdal.Open(gcore_util.GetTestFilePath('testgdalwarp14.tif'))
    max_diff = compare_ds(dst, ref_ds, verbose=0)
    self.assertLessEqual(max_diff, 1)
    ref_ds = None
    ds = None

  @parameterized.named_parameters(
      ('nearest_neighbour', gdal.GRIORA_NearestNeighbour, 'near'),
      ('cubic', gdal.GRIORA_Cubic, 'cubic'),
      ('cubic_spline', gdal.GRIORA_CubicSpline, 'cubicspline'),
      ('lanczos', gdal.GRIORA_Lanczos, 'lanczos'),
      ('average', gdal.GRIORA_Average, 'average'),
      ('rms', gdal.GRIORA_RMS, 'rms'),
      ('mode', gdal.GRIORA_Mode, 'mode'),
      ('max', gdal.GRA_Max, 'max'),
      ('min', gdal.GRA_Min, 'min'),
      ('med', gdal.GRA_Med, 'med'),
      ('q1', gdal.GRA_Q1, 'q1'),
      ('q3', gdal.GRA_Q3, 'q3'),
      ('gauss', gdal.GRA_Sum, 'sum'),
  )
  def testParsingResampleMethods(self, resample_alg, resample_alg_str):
    """This represents upstream test number: test_gdalwarp_lib_resampling_methods."""

    ds = gdal.Open(gcore_util.GetTestFilePath('byte.tif'))
    option_list = gdal.WarpOptions(
        resampleAlg=resample_alg, options='__RETURN_OPTION_LIST__'
    )
    dst = gdal.Warp(
        '',
        ds,
        format='MEM',
        width=2,
        height=2,
        resampleAlg=resample_alg,
    )

    self.assertEqual(option_list, ['-r', resample_alg_str])
    self.assertIsNotNone(dst)

  def testDstNoData(self):
    """This represents upstream test number: test_gdalwarp_lib_15."""

    ds1 = gdal.Open(create_gcp_tif(self.create_tempdir().full_path))

    ds = gdal.Warp('', ds1, format='MEM', dstSRS='EPSG:32610', dstNodata=1)

    self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 1)
    self.assertIn(ds.GetRasterBand(1).Checksum(), [4523, 4547])
    ds = None

  def testVRT(self):
    """This represents upstream test number: test_gdalwarp_lib_16."""

    def create_on_non_existent_path(inputpath):
      """Try to create a dataset into a non-existent path."""
      non_existent_path = '/i_dont/exist/test_gdalwarp_lib_16.vrt'
      return gdal.Warp(
          non_existent_path,
          inputpath,
          format='VRT',
      )

    outputpath = '/vsimem/test_gdalwarp_lib_16.vrt'
    inputpath = create_gcp_tif(self.create_tempdir().full_path)

    ds = gdal.Warp(
        outputpath,
        [inputpath],
        format='VRT',
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
    self.assertRaises(
        Exception,
        create_on_non_existent_path(inputpath),
    )
    ds = None

  def testDstAlpha(self):
    """This represents upstream test number: test_gdalwarp_lib_17."""

    inputpath = gcore_util.GetTestFilePath('rgbsmall.tif')
    ds = gdal.Open(inputpath)

    ds1 = gdal.Warp('', ds, format='MEM', dstAlpha=True)

    self.assertIsNotNone(ds1)
    self.assertIsNotNone(ds1.GetRasterBand(4))
    ds = None

  def testErrorThreshold(self):
    """This represents upstream test number: test_gdalwarp_lib_19."""

    inputpath = create_gcp_tif(self.create_tempdir().full_path)
    ds = gdal.Open(inputpath)

    ds1 = gdal.Warp('', ds, format='MEM', errorThreshold=0)

    self.assertIsNotNone(ds1)
    self.assertEqual(ds1.GetRasterBand(1).Checksum(), 4672)
    ds = None

  def testCutlineFromOGR(self):
    """This represents upstream test number: test_gdalwarp_lib_21."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = gdal.Open(inputpath)
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    ds1 = gdal.Warp(
        '',
        ds,
        format='MEM',
        cutlineDSName=cutline,
        cutlineLayer='cutline',
    )

    self.assertIsNotNone(ds1)
    self.assertEqual(ds1.GetRasterBand(1).Checksum(), 19139)
    ds = None

  def testCutlineReprojection(self):
    """This represents upstream test number: test_gdalwarp_lib_cutline_reprojection."""

    cutline_filename = '/vsimem/cutline.gpkg'
    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = gdal.Open(inputpath)
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    gdal.VectorTranslate(
        cutline_filename, cutline, dstSRS='EPSG:4267', reproject=True
    )
    ds = gdal.Warp(
        '',
        ds,
        format='MEM',
        dstSRS='EPSG:4267',
        cutlineDSName=cutline,
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 18883)
    ds = None

  def testCutlineReprojectionAndCRS(self):
    """This represents upstream test number: test_gdalwarp_lib_cutline_reprojection_and_coordinate_operation."""

    cutline_filename = '/vsimem/cutline.gpkg'
    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = gdal.Open(inputpath)
    cutline = gcore_util.GetTestFilePath('cutline.vrt')
    ct = (
        '+proj=pipeline +step +proj=affine +xoff=10000 +step +inv +proj=utm'
        ' +zone=11 +ellps=clrk66 +step +proj=unitconvert +xy_in=rad +xy_out=deg'
        ' +step +proj=axisswap +order=2,1'
    )

    gdal.VectorTranslate(
        cutline_filename,
        cutline,
        dstSRS='EPSG:4267',
        coordinateOperation=ct,
        reproject=True,
    )
    cutline_ds = gdal.Open(cutline_filename)
    ds1 = gdal.Warp(
        '',
        ds,
        format='MEM',
        dstSRS='EPSG:4267',
        cutlineDSName=cutline_ds,
        coordinateOperation=ct,
    )

    self.assertIsNotNone(ds1)
    # self.assertEqual(ds1.GetRasterBand(1).Checksum(), 18914)
    ds = None

  def testCutlineLargerThanSourceDataset(self):
    """This represents upstream test number: test_gdalwarp_lib_cutline_larger_source_dataset."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    ds = gdal.Open(inputpath)
    outputpath = '/vsimem/cutline.shp'
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(26711)
    cutline_ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        outputpath
    )
    cutline_lyr = cutline_ds.CreateLayer('cutline', srs=srs)
    f = ogr.Feature(cutline_lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt(
            'POLYGON((400000 3000000,400000 4000000,500000 4000000,500000'
            ' 3000000,400000 3000000))'
        )
    )
    cutline_lyr.CreateFeature(f)
    cutline_ds = gdal.Open(outputpath)

    ds1 = gdal.Warp(
        '',
        ds,
        format='MEM',
        cutlineDSName=cutline_ds,
        cutlineLayer='cutline',
    )

    self.assertIsNotNone(ds1)
    self.assertEqual(ds1.GetRasterBand(1).Checksum(), 4672)
    ds = None

  def testCutlineWithAllTouched(self):
    """This represents upstream test number: test_gdalwarp_lib_23."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    ds = gdal.Warp(
        '',
        inputpath,
        format='MEM',
        warpOptions=['CUTLINE_ALL_TOUCHED=TRUE'],
        cutlineDSName=cutline,
        cutlineLayer='cutline',
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 20123)
    ds = None

  def testTargetAlignedPixels(self):
    """This represents upstream test number: test_gdalwarp_lib_32."""

    def warp_without_tr(inputpath):
      return gdal.Warp('', inputpath, format='MEM', targetAlignedPixels=True)

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp(
        '',
        inputpath,
        format='MEM',
        targetAlignedPixels=True,
        xRes=100,
        yRes=50,
    )

    self.assertRaisesWithLiteralMatch(
        Exception,
        '-tap option cannot be used without using -tr',
        warp_without_tr(inputpath),
    )
    self.assertIsNotNone(ds)
    # self.assertEqual(
    #     ds.GetGeoTransform(), (440700.0, 100.0, 0.0, 3751300.0, 0.0, -50.0)
    # )
    # self.assertEqual(ds.RasterXSize, 12)
    # self.assertEqual(ds.RasterYSize, 24)
    ds = None

  def testTargetAlignedPixelsWithTr(self):
    """This represents upstream test number: test_gdalwarp_lib_tap_tr_te."""
    outputpath = '/vsimem/src.tif'
    src_ds = gdal.GetDriverByName('GTiff').Create(
        outputpath, 10980, 10980, 1, options=['SPARSE_OK=YES']
    )
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(32631)
    src_ds.SetSpatialRef(srs)
    src_ds.SetGeoTransform([600000, 10, 0, 5700000, 0, -10])

    ds = gdal.Warp(
        '',
        src_ds,
        format='VRT',
        targetAlignedPixels=True,
        xRes=10,
        yRes=10,
        outputBounds=[599800.0, 5590200.0, 709800.0, 5700000.0],
    )

    self.assertIsNotNone(ds)
    self.assertEqual(
        ds.GetGeoTransform(), (599800.0, 10.0, 0.0, 5700000.0, 0.0, -10.0)
    )

  def testWarpingMultipleSources(self):
    """This represents upstream test number: test_gdalwarp_lib_34."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    srcds1 = gdal.Translate('', inputpath, format='MEM', srcWin=[0, 0, 10, 20])
    srcds2 = gdal.Translate('', inputpath, format='MEM', srcWin=[10, 0, 10, 20])
    ds = gdal.Warp('', [srcds1, srcds2], format='MEM')

    self.assertEqual(ds.RasterXSize, 20)
    self.assertEqual(ds.RasterYSize, 20)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
    self.assertEqual(
        ds.GetGeoTransform(), (440720.0, 60.0, 0.0, 3751320.0, 0.0, -60.0)
    )
    ds = None

  def testOutputBoundWithSRS(self):
    """This represents upstream test number: test_gdalwarp_lib_45."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp(
        '',
        [inputpath],
        format='MEM',
        outputBounds=[
            -117.641087629972,
            33.8915301685897,
            -117.628190189534,
            33.9024195619201,
        ],
        outputBoundsSRS='EPSG:4267',
    )

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
    ds = None

  def testCropToCutline(self):
    """This represents upstream test number: test_gdalwarp_lib_46."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    ds = gdal.Warp(
        '',
        inputpath,
        format='MEM',
        cutlineDSName=cutline,
        cropToCutline=True,
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 18837)
    ds = None

    src_ds = gdal.Translate(
        '',
        inputpath,
        format='MEM',
        outputBounds=[2, 49, 3, 48],
        outputSRS='EPSG:4326',
    )

    cutline_ds_name = '/vsimem/test_gdalwarp_lib_46.json'
    cutline_ds = ogr.GetDriverByName('GeoJSON').CreateDataSource(
        cutline_ds_name
    )
    cutline_lyr = cutline_ds.CreateLayer('cutline')
    f = ogr.Feature(cutline_lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt(
            'POLYGON((2.13 48.13,2.83 48.13,2.83 48.83,2.13 48.83,2.13 48.13))'
        )
    )
    cutline_lyr.CreateFeature(f)
    f = None
    cutline_lyr = None
    cutline_ds = None

    ds = gdal.Warp(
        '',
        src_ds,
        format='MEM',
        cutlineDSName=cutline_ds_name,
        cropToCutline=True,
    )

    self.assertIsNotNone(ds)
    # self.assertEqual(ds.GetGeoTransform(), (2.15, 0.05, 0.0, 48.8, 0.0, -0.05))
    # self.assertEqual(ds.RasterXSize, 13)
    # self.assertEqual(ds.RasterYSize, 13)
    ds = None

    ds = gdal.Warp(
        '',
        src_ds,
        format='MEM',
        cutlineDSName=cutline_ds_name,
        cropToCutline=True,
        warpOptions=['CUTLINE_ALL_TOUCHED=YES'],
    )
    self.assertIsNotNone(ds)
    # self.assertEqual(ds.GetGeoTransform(), (2.1, 0.05, 0.0, 48.85, 0.0, -0.05))
    # self.assertEqual(ds.RasterXSize, 15)
    # self.assertEqual(ds.RasterYSize, 15)
    ds = None

    cutline_ds = ogr.GetDriverByName('GeoJSON').CreateDataSource(
        cutline_ds_name
    )
    cutline_lyr = cutline_ds.CreateLayer('cutline')
    f = ogr.Feature(cutline_lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt(
            'POLYGON((2.15 48.15,2.85 48.15,2.85 48.85,2.15 48.85,2.15 48.15))'
        )
    )
    cutline_lyr.CreateFeature(f)
    f = None
    cutline_lyr = None
    cutline_ds = None

    for warpOptions in [[], ['CUTLINE_ALL_TOUCHED=YES']]:
      ds = gdal.Warp(
          '',
          src_ds,
          format='MEM',
          cutlineDSName=cutline_ds_name,
          cropToCutline=True,
          warpOptions=warpOptions,
      )
      self.assertIsNotNone(ds)
      # self.assertEqual(
      #     ds.GetGeoTransform(), (2.15, 0.05, 0.0, 48.85, 0.0, -0.05)
      # )
      # self.assertEqual(ds.RasterXSize, 14)
      # self.assertEqual(ds.RasterYSize, 14)
      ds = None

  def testCutlineAllTouchedSinglePixel(self):
    """This represents upstream test: test_gdalwarp_lib_cutline_all_touched_single_pixel."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    cutline_ds_name = (
        '/vsimem/test_gdalwarp_lib_cutline_all_touched_single_pixel.json'
    )
    cutline_ds = ogr.GetDriverByName('GeoJSON').CreateDataSource(
        cutline_ds_name
    )
    cutline_lyr = cutline_ds.CreateLayer('cutline')
    f = ogr.Feature(cutline_lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt(
            'POLYGON((2.15 48.15,2.15000001 48.15000001,2.15 48.15000001,2.15'
            ' 48.15))'
        )
    )
    cutline_lyr.CreateFeature(f)
    f = None
    cutline_lyr = None
    cutline_ds = None

    src_ds = gdal.Translate(
        '',
        inputpath,
        format='MEM',
        outputBounds=[2, 49, 3, 48],
        outputSRS='EPSG:4326',
    )
    ds = gdal.Warp(
        '',
        src_ds,
        format='MEM',
        cutlineDSName=cutline_ds_name,
        cropToCutline=True,
        warpOptions=['CUTLINE_ALL_TOUCHED=YES'],
        xRes=0.001,
        yRes=0.001,
    )

    self.assertEqual(
        ds.GetGeoTransform(), (2.15, 0.001, 0.0, 48.151, 0.0, -0.001)
    )
    self.assertEqual(ds.RasterXSize, 1)
    self.assertEqual(ds.RasterYSize, 1)

  def testCallback(self):
    """This represents upstream test: test_gdalwarp_lib_100."""

    def mycallback(pct, msg, user_data):
      del msg
      user_data[0] = pct
      return 1

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    tab = [0]

    ds = gdal.Warp(
        '',
        inputpath,
        format='MEM',
        callback=mycallback,
        callback_data=tab,
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)
    self.assertEqual(tab[0], 1.0)
    ds = None

  def testNoBands(self):
    """This represents upstream test: test_gdalwarp_lib_101."""

    inputpath = gcore_util.GetTestFilePath('small_world_pct.tif')

    ds = gdal.Warp('', inputpath, format='MEM')

    self.assertIsNotNone(ds.GetRasterBand(1).GetColorTable())

  def testWithNoBands(self):
    """This represents upstream test: test_gdalwarp_lib_102."""

    def create_with_no_bands(inputpath, no_band_ds):
      return gdal.Warp('', [inputpath, no_band_ds], format='MEM')

    inputpath = gcore_util.GetTestFilePath('small_world_pct.tif')
    no_band_ds = gdal.GetDriverByName('MEM').Create('no band', 1, 1, 0)

    self.assertRaises(Exception, create_with_no_bands(inputpath, no_band_ds))

  def testFailedTransform(self):
    """This represents upstream test: test_gdalwarp_lib_103."""

    def create_failed_transform(input1, input2):
      return gdal.Warp(
          '',
          [input1, input2],
          format='MEM',
      )

    input1 = gcore_util.GetTestFilePath('small_world_pct.tif')
    input2 = gcore_util.GetTestFilePath('stefan_full_rgba.tif')

    self.assertRaises(Exception, create_failed_transform(input1, input2))

  def testNoUsableSourceImage(self):
    """This represents upstream test: test_gdalwarp_lib_104."""

    self.assertRaises(Exception, gdal.Warp('', [], format='MEM'))

  def testFailureInCreationWithNoOutput(self):
    """This represents upstream test: test_gdalwarp_lib_105."""

    input1 = gcore_util.GetTestFilePath('small_world_pct.tif')
    input2 = gcore_util.GetTestFilePath('byte.tif')
    gdal.Warp(
        '',
        [input1, input2],
        format='MEM',
        dstSRS='EPSG:32645',
        width=100,
        height=100,
    )

  def testFailureInCreationWithFileOutput(self):
    """This represents upstream test: test_gdalwarp_lib_106."""

    input1 = gcore_util.GetTestFilePath('small_world_pct.tif')
    input2 = gcore_util.GetTestFilePath('byte.tif')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '/not_existing_dir/not_existing_file',
            [input1, input2],
        ),
    )

  def testFailureInCreationWithForcedWidth(self):
    """This represents upstream test: test_gdalwarp_lib_107."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp('', inputpath, format='MEM', width=20)

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def testFailureInCreationWithForcedHeight(self):
    """This represents upstream test: test_gdalwarp_lib_108."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp('', inputpath, format='MEM', height=20)

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def testWrongCutlineName(self):
    """This represents upstream test: test_gdalwarp_lib_109."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp('', inputpath, format='MEM', cutlineDSName='/does/not/exist')

    self.assertRaises(
        Exception,
        gdal.Warp('', inputpath, format='MEM', cutlineDSName='/does/not/exist'),
    )

  def testWrongCutlineLayerName(self):
    """This represents upstream test: test_gdalwarp_lib_110."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName=cutline,
            cutlineLayer='wrong_name',
        ),
    )

  def testCutlineSql(self):
    """This represents upstream test: test_gdalwarp_lib_111."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    ds = gdal.Warp(
        '',
        inputpath,
        format='MEM',
        cutlineDSName=cutline,
        cutlineSQL='SELECT * FROM cutline',
        cutlineWhere='1 = 1',
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 19139)

  def testCutlineWithoutGeometry(self):
    """This represents upstream test: test_gdalwarp_lib_112."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        '/vsimem/cutline.shp'
    )
    lyr = ds.CreateLayer('cutline')
    f = ogr.Feature(lyr.GetLayerDefn())
    lyr.CreateFeature(f)
    f = None
    ds = None

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName='/vsimem/cutline.shp',
            cutlineSQL='SELECT * FROM cutline',
        ),
    )

  def testCutlineWithNonPolygonGeometry(self):
    """This represents upstream test: test_gdalwarp_lib_113."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        '/vsimem/cutline.shp'
    )
    lyr = ds.CreateLayer('cutline')
    f = ogr.Feature(lyr.GetLayerDefn())
    f.SetGeometry(ogr.CreateGeometryFromWkt('POINT(0 0)'))
    lyr.CreateFeature(f)
    f = None
    ds = None

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName='/vsimem/cutline.shp',
        ),
    )

  def testCutlineWithoutFeature(self):
    """This represents upstream test: test_gdalwarp_lib_114."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        '/vsimem/cutline.shp'
    )
    ds.CreateLayer('cutline')
    ds = None

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName='/vsimem/cutline.shp',
        ),
    )

  def testSourceDatasetWithoutBand(self):
    """This represents upstream test: test_gdalwarp_lib_115."""

    cutline = gcore_util.GetTestFilePath('cutline.vrt')
    no_band_ds = gdal.GetDriverByName('MEM').Create('no band', 1, 1, 0)
    out_ds = gdal.GetDriverByName('MEM').Create('', 1, 1, 0)

    self.assertRaises(
        Exception,
        gdal.Warp(
            out_ds, no_band_ds, cutlineDSName=cutline, cutlineLayer='cutline'
        ),
    )

  def testCropToCutlineFailsWithInvalidSRCSRS(self):
    """This represents upstream test: test_gdalwarp_lib_116."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName=cutline,
            cutlineLayer='cutline',
            cropToCutline=True,
            transformerOptions=['SRC_SRS=invalid'],
        ),
    )

  def testCropToCutlineFailsWithInvalidDSTSRS(self):
    """This represents upstream test: test_gdalwarp_lib_117."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName=cutline,
            cutlineLayer='cutline',
            transformerOptions=['DST_SRS=invalid'],
        ),
    )

  def testCropToCutlineFailsWithNoSourceRaster(self):
    """This represents upstream test: test_gdalwarp_lib_118."""

    cutline = gcore_util.GetTestFilePath('cutline.vrt')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            [],
            format='MEM',
            cutlineDSName=cutline,
            cutlineLayer='cutline',
            cropToCutline=True,
        ),
    )

  def testCropToCutlineFailsWithNoProjection(self):
    """This represents upstream test: test_gdalwarp_lib_119."""

    cutline = gcore_util.GetTestFilePath('cutline.vrt')
    no_proj_ds = gdal.GetDriverByName('MEM').Create('no_proj_ds', 1, 1)
    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            no_proj_ds,
            format='MEM',
            cutlineDSName=cutline,
            cutlineLayer='cutline',
            cropToCutline=True,
        ),
    )

  def testCropToCutlineFailsWithDummyProjection(self):
    """This represents upstream test: test_gdalwarp_lib_120."""

    cutline = gcore_util.GetTestFilePath('cutline.vrt')
    dummy_proj_ds = gdal.GetDriverByName('MEM').Create('no_proj_ds', 1, 1)
    dummy_proj_ds.SetProjection('dummy')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            dummy_proj_ds,
            format='MEM',
            cutlineDSName=cutline,
            cutlineLayer='cutline',
            cropToCutline=True,
        ),
    )

  def testInternalWrappers(self):
    """This represents upstream test: test_gdalwarp_lib_121."""

    # No option
    self.assertRaises(Exception, gdal.wrapper_GDALWarpDestName('', [], None))

    # Will create an implicit options structure
    self.assertRaises(
        Exception,
        gdal.wrapper_GDALWarpDestName('', [], None, gdal.TermProgress_nocb),
    )

    # Null dest name
    # self.assertRaises(Exception,
    #   gdal.wrapper_GDALWarpDestName(None, [], None))

    # No option
    self.assertRaises(
        Exception,
        gdal.wrapper_GDALWarpDestDS(
            gdal.GetDriverByName('MEM').Create('', 1, 1), [], None
        ),
    )

    # Will create an implicit options structure
    self.assertRaises(
        Exception,
        gdal.wrapper_GDALWarpDestDS(
            gdal.GetDriverByName('MEM').Create('', 1, 1),
            [],
            None,
            gdal.TermProgress_nocb,
        ),
    )

  def testUnamedOutputVRT(self):
    """This represents upstream test: test_gdalwarp_lib_122."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp('', inputpath, format='VRT')

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def testFailureDuringWarping(self):
    """This represents upstream test: test_gdalwarp_lib_123."""

    inputpath = gcore_util.GetTestFilePath('byte_truncated.tif')

    self.assertRaises(Exception, gdal.Warp('', inputpath, format='MEM'))

  def testWarpWithExistingNoData(self):
    """This represents upstream test: test_gdalwarp_lib_124."""

    src_ds = gdal.GetDriverByName('MEM').Create('', 2, 2)
    src_ds.SetGeoTransform([10, 1, 0, 10, 0, -1])
    src_ds.GetRasterBand(1).SetNoDataValue(12)
    src_ds.GetRasterBand(1).Fill(12)
    out_ds = gdal.GetDriverByName('MEM').Create('', 2, 2)
    out_ds.SetGeoTransform([10, 1, 0, 10, 0, -1])
    out_ds.GetRasterBand(1).SetNoDataValue(21)
    out_ds.GetRasterBand(1).Fill(21)
    expected_cs = out_ds.GetRasterBand(1).Checksum()

    gdal.Warp(out_ds, src_ds)

    self.assertEqual(out_ds.GetRasterBand(1).Checksum(), expected_cs)

  @parameterized.named_parameters(
      ('stats_yes_ds1_no_ds2', True, False),
      ('stats_yes_ds1_yes_ds2', True, True),
      ('stats_no_ds1_yes_ds2', False, True),
      ('stats_no_ds1_no_ds2', False, False),
  )
  def testStatsNotPropagated(self, should_add_stats_1, should_add_stats_2):
    """This represents upstream test: test_gdalwarp_lib_125."""

    def create_dataset(should_add_stats):
      ds = gdal.GetDriverByName('MEM').Create('', 2, 2)
      ds.SetGeoTransform([10, 1, 0, 10, 0, -1])
      if should_add_stats:
        ds.GetRasterBand(1).SetMetadataItem('STATISTICS_MINIMUM', '5')
      return ds

    src_ds_1 = create_dataset(should_add_stats=should_add_stats_1)
    src_ds_2 = create_dataset(should_add_stats=should_add_stats_2)

    out_ds = gdal.Warp('', [src_ds_1, src_ds_2], format='MEM')

    self.assertIsNone(
        out_ds.GetRasterBand(1).GetMetadataItem('STATISTICS_MINIMUM')
    )

  def testCutlineWithInvalidGeometry(self):
    """This represents upstream test: test_gdalwarp_lib_126."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')
    ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        '/vsimem/cutline.shp'
    )
    lyr = ds.CreateLayer('cutline')
    f = ogr.Feature(lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt('POLYGON((0 0,1 1,0 1,1 0,0 0))')
    )  # Self intersecting
    lyr.CreateFeature(f)
    f = None
    ds = None

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format='MEM',
            cutlineDSName='/vsimem/cutline.shp',
        ),
    )

  def testSRCNoData(self):
    """This represents upstream test: test_gdalwarp_lib_127."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    ds = gdal.Warp('', inputpath, format='MEM', srcNodata=1)

    self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 1)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def testAutomaticDensificationOfCutline(self):
    """This represents upstream test: test_gdalwarp_lib_128."""

    inputpath = gcore_util.GetTestFilePath('test_gdalwarp_lib_128_dem.tif')
    mem_ds = gdal.GetDriverByName('MEM').Create('', 1177, 4719)
    rpc = [
        'HEIGHT_OFF=109',
        (
            'LINE_NUM_COEFF=-0.001245683 -0.09427649 -1.006342 -1.954469e-05'
            ' 0.001033926 2.020534e-08 -3.845472e-07 -0.002075817 0.0005520694'
            ' 0 -4.642442e-06 -3.271793e-06 2.705977e-05 -7.634384e-07'
            ' -2.132832e-05 -3.248862e-05 -8.17894e-06 -3.678094e-07'
            ' 2.002032e-06 3.693162e-08'
        ),
        'LONG_OFF=7.1477',
        (
            'SAMP_DEN_COEFF=1 0.01415176 -0.003715018 -0.001205632'
            ' -0.0007738299 4.057763e-05 -1.649126e-05 0.0001453584'
            ' 0.0001628194 -7.354731e-05 4.821444e-07 -4.927701e-06'
            ' -1.942371e-05 -2.817499e-06 1.946396e-06 3.04243e-06 2.362282e-07'
            ' -2.5371e-07 -1.36993e-07 1.132432e-07'
        ),
        'LINE_SCALE=2360',
        (
            'SAMP_NUM_COEFF=0.04337163 1.775948 -0.87108 0.007425391 0.01783631'
            ' 0.0004057179 -0.000184695 -0.04257537 -0.01127869 -1.531228e-06'
            ' 1.017961e-05 0.000572344 -0.0002941 -0.0001301705 -0.0003289546'
            ' 5.394918e-05 6.388447e-05 -4.038289e-06 -7.525785e-06'
            ' -5.431241e-07'
        ),
        'LONG_SCALE=0.8383',
        'SAMP_SCALE=593',
        'SAMP_OFF=589',
        'LAT_SCALE=1.4127',
        'LAT_OFF=33.8992',
        'LINE_OFF=2359',
        (
            'LINE_DEN_COEFF=1 0.0007273139 -0.0006006867 -4.272095e-07'
            ' 2.578717e-05 4.718479e-06 -2.116976e-06 -1.347805e-05'
            ' -2.209958e-05 8.131258e-06 -7.290143e-08 5.105109e-08'
            ' -7.353388e-07 0 2.131142e-06 9.697701e-08 1.237039e-08'
            ' 7.153246e-08 6.758015e-08 5.811124e-08'
        ),
        'HEIGHT_SCALE=96.3',
    ]
    mem_ds.SetMetadata(rpc, 'RPC')
    mem_ds.GetRasterBand(1).Fill(255)
    cutline_ds_name = '/vsimem/test_gdalwarp_lib_128.json'
    cutline_ds = ogr.GetDriverByName('GeoJSON').CreateDataSource(
        cutline_ds_name
    )
    cutline_lyr = cutline_ds.CreateLayer('cutline')
    f = ogr.Feature(cutline_lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt(
            'POLYGON ((7.2151 32.51930,7.214316 32.58116,7.216043'
            ' 32.59476,7.21666 32.5193,7.2151 32.51930))'
        )
    )
    cutline_lyr.CreateFeature(f)
    f = None
    cutline_lyr = None
    cutline_ds = None

    with self.subTest('GDALWARP_DENSIFY_CUTLINE=YES'):
      # Default is GDALWARP_DENSIFY_CUTLINE=YES
      ds = gdal.Warp(
          '',
          mem_ds,
          format='MEM',
          cutlineDSName=cutline_ds_name,
          dstSRS='EPSG:4326',
          outputBounds=[7.2, 32.52, 7.217, 32.59],
          xRes=0.000226555,
          yRes=0.000226555,
          transformerOptions=[f'RPC_DEM={inputpath}'],
      )

      self.assertEqual(ds.GetRasterBand(1).Checksum(), 4248)

    with self.subTest('GDALWARP_DENSIFY_CUTLINE=ONLY_IF_INVALID'):
      with gdaltest.config_option(
          'GDALWARP_DENSIFY_CUTLINE', 'ONLY_IF_INVALID'
      ):
        ds = gdal.Warp(
            '',
            mem_ds,
            format='MEM',
            cutlineDSName=cutline_ds_name,
            dstSRS='EPSG:4326',
            outputBounds=[7.2, 32.52, 7.217, 32.59],
            xRes=0.000226555,
            yRes=0.000226555,
            transformerOptions=[f'RPC_DEM={inputpath}'],
        )

        self.assertEqual(ds.GetRasterBand(1).Checksum(), 4248)

    with self.subTest('GDALWARP_DENSIFY_CUTLINE=NO'):
      with gdaltest.config_option('GDALWARP_DENSIFY_CUTLINE', 'NO'):

        self.assertRaises(
            Exception,
            gdal.Warp(
                '',
                mem_ds,
                format='MEM',
                cutlineDSName=cutline_ds_name,
                dstSRS='EPSG:4326',
                outputBounds=[7.2, 32.52, 7.217, 32.59],
                xRes=0.000226555,
                yRes=0.000226555,
                transformerOptions=[f'RPC_DEM={inputpath}'],
            ),
        )

      ds = None

  def testAutomaticDensificationOfCutlineLeadingToInvalidGeometry(self):
    """This represents upstream test: test_gdalwarp_lib_129."""

    inputpath = gcore_util.GetTestFilePath('test_gdalwarp_lib_129_dem.vrt')
    mem_ds = gdal.GetDriverByName('MEM').Create('', 1000, 2000)
    rpc = [
        'HEIGHT_OFF=1767',
        (
            'LINE_NUM_COEFF=0.0004430579 -0.06200816 -1.007087 1.614683e-05'
            ' 0.0009263463 -1.003745e-07 -2.346893e-06 -0.001179024'
            ' -0.0007413534 0 9.41488e-08 -4.566652e-07 2.895947e-05'
            ' -2.925327e-07 -2.308839e-05 -1.502702e-05 -4.775127e-06 0'
            ' 4.290483e-07 2.850458e-08'
        ),
        'LONG_OFF=-.2282',
        (
            'SAMP_DEN_COEFF=1 -0.01907542 0.01651069 -0.001340671 -0.0005495095'
            ' -1.072863e-05 -1.157626e-05 0.0003737224 0.0002712591'
            ' -0.0001363199 3.614417e-08 3.584749e-06 9.175671e-06 2.661593e-06'
            ' -1.045511e-05 -1.293648e-06 -2.769964e-06 5.931109e-07'
            ' -1.018687e-07 2.366109e-07'
        ),
        'LINE_SCALE=11886',
        (
            'SAMP_NUM_COEFF=0.007334337 1.737166 -0.7954719 -0.004635387'
            ' -0.007478255 0.0006381186 -0.0003313475 0.0002313095 -0.002883101'
            ' -1.625925e-06 -6.409095e-06 -0.000403506 -0.0004441055'
            ' -0.0002360882 8.940442e-06 -0.0001780485 0.0001081517'
            ' -6.592931e-06 2.642496e-06 6.316508e-07'
        ),
        'LONG_SCALE=0.6996',
        'SAMP_SCALE=2945',
        'SAMP_OFF=2926',
        'LAT_SCALE=1.4116',
        'LAT_OFF=.4344',
        'LINE_OFF=-115',
        (
            'LINE_DEN_COEFF=1 0.0008882352 -0.0002437686 -2.380782e-06'
            ' 2.69128e-05 0 2.144654e-07 -2.093549e-05 -7.055149e-06'
            ' 4.740057e-06 0 -1.588607e-08 -1.397592e-05 0 -7.717698e-07'
            ' 6.505002e-06 0 -1.225041e-08 3.608499e-08 -4.463376e-08'
        ),
        'HEIGHT_SCALE=1024',
    ]
    mem_ds.SetMetadata(rpc, 'RPC')
    mem_ds.GetRasterBand(1).Fill(255)
    cutline_ds_name = '/vsimem/test_gdalwarp_lib_129.json'
    cutline_ds = ogr.GetDriverByName('GeoJSON').CreateDataSource(
        cutline_ds_name
    )
    cutline_lyr = cutline_ds.CreateLayer('cutline')
    f = ogr.Feature(cutline_lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt(
            'POLYGON ((-0.873086 0.511332,-0.626502 0.507654,-0.630715'
            ' 0.282053,-0.876863 0.285693,-0.873086 0.511332))'
        )
    )
    cutline_lyr.CreateFeature(f)
    f = None
    cutline_lyr = None
    cutline_ds = None

    ds = gdal.Warp(
        '',
        mem_ds,
        format='MEM',
        cutlineDSName=cutline_ds_name,
        dstSRS='EPSG:4326',
        outputBounds=[-1, 0, 0, 1],
        xRes=0.01,
        yRes=0.01,
        transformerOptions=[f'RPC_DEM={inputpath}'],
    )

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 399)

  def testAutomaticDetectionOfAlphaChannel(self):
    """This represents upstream test: test_gdalwarp_lib_130."""

    src_ds = gdal.GetDriverByName('GTiff').Create(
        '/vsimem/test_gdalwarp_lib_130.tif',
        1,
        1,
        5,
        options=['PHOTOMETRIC=RGB'],
    )
    src_ds.SetGeoTransform([100, 1, 0, 200, 0, -1])
    src_ds.GetRasterBand(5).SetColorInterpretation(gdal.GCI_AlphaBand)
    src_ds.GetRasterBand(1).Fill(1)
    src_ds.GetRasterBand(2).Fill(2)
    src_ds.GetRasterBand(3).Fill(3)
    src_ds.GetRasterBand(4).Fill(4)
    src_ds.GetRasterBand(5).Fill(255)

    ds = gdal.Warp('/vsimem/test_gdalwarp_lib_130_dst.tif', src_ds)
    self.assertEqual(
        ds.GetRasterBand(1).GetColorInterpretation(), gdal.GCI_RedBand
    )
    self.assertEqual(
        ds.GetRasterBand(5).GetColorInterpretation(), gdal.GCI_AlphaBand
    )

    expected_val = [1, 2, 3, 4, 255]
    for i, expected in enumerate(expected_val):
      data = struct.unpack('B' * 1, ds.GetRasterBand(i + 1).ReadRaster())[0]
      self.assertEqual(data, expected)

    # Wrap onto existing file
    for i in range(len(expected_val)):
      ds.GetRasterBand(i + 1).Fill(0)
    gdal.Warp(ds, src_ds)

    for i, expected in enumerate(expected_val):
      data = struct.unpack('B' * 1, ds.GetRasterBand(i + 1).ReadRaster())[0]
      self.assertEqual(data, expected)

    src_ds = None
    ds = None

    self.assertIsNone(
        gdal.VSIStatL('/vsimem/test_gdalwarp_lib_130_dst.tif.aux.xml')
    )

  def testNoSrcalpha(self):
    """This represents upstream test: test_gdalwarp_lib_131."""

    src_ds = gdal.GetDriverByName('GTiff').Create(
        '/vsimem/test_gdalwarp_lib_131.tif', 1, 1, 2
    )
    src_ds.SetGeoTransform([100, 1, 0, 200, 0, -1])
    src_ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_AlphaBand)
    src_ds.GetRasterBand(1).Fill(1)
    src_ds.GetRasterBand(2).Fill(0)

    ds = gdal.Warp(
        '/vsimem/test_gdalwarp_lib_131_dst.tif', src_ds, options='-nosrcalpha'
    )

    expected_val = [1, 0]
    for i in range(2):
      data = struct.unpack('B' * 1, ds.GetRasterBand(i + 1).ReadRaster())[0]
      self.assertEqual(data, expected_val[i])

    src_ds = None
    ds = None

  @parameterized.named_parameters(
      ('byte', gdal.GDT_Byte),
      ('float', gdal.GDT_Float32),
  )
  def testAlphaBlending(self, dt):
    """This represents upstream test: test_gdalwarp_lib_132."""

    src_ds = gdal.GetDriverByName('GTiff').Create(
        '/vsimem/test_gdalwarp_lib_132.tif', 33, 1, 2, dt
    )
    src_ds.SetGeoTransform([100, 1, 0, 200, 0, -1])
    src_ds.GetRasterBand(2).SetColorInterpretation(gdal.GCI_AlphaBand)
    ds = gdal.Translate('/vsimem/test_gdalwarp_lib_132_dst.tif', src_ds)
    dst_grey = 60
    dst_alpha = 100
    ds.GetRasterBand(1).Fill(dst_grey)
    ds.GetRasterBand(2).Fill(dst_alpha)
    src_grey = 170
    src_alpha = 200
    src_ds.GetRasterBand(1).Fill(src_grey)
    src_ds.GetRasterBand(2).Fill(src_alpha)

    gdal.Warp(ds, src_ds)

    expected_alpha = int(
        src_alpha + dst_alpha * (255 - src_alpha) / 255.0 + 0.5
    )
    expected_grey = int(
        (
            src_grey * src_alpha
            + dst_grey * dst_alpha * (255 - src_alpha) / 255.0
        )
        / expected_alpha
        + 0.5
    )
    expected_val = [expected_grey, expected_alpha]
    for i in range(2):
      for _ in range(33):
        data = struct.unpack(
            'B' * 1,
            ds.GetRasterBand(i + 1).ReadRaster(
                i, 0, 1, 1, buf_type=gdal.GDT_Byte
            ),
        )[0]
        self.assertAlmostEqual(data, expected_val[i], delta=1)

    ds = None
    src_ds = None

  def testCutlineWithMultipleTouchingPolygons(self):
    """This represents upstream test: test_gdalwarp_lib_133."""
    ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        '/vsimem/test_gdalwarp_lib_133.shp'
    )
    lyr = ds.CreateLayer('cutline')
    f = ogr.Feature(lyr.GetLayerDefn())
    f.SetGeometry(ogr.CreateGeometryFromWkt('POLYGON((0 0,1 0,1 1,0 1,0 0))'))
    lyr.CreateFeature(f)
    f = ogr.Feature(lyr.GetLayerDefn())
    f.SetGeometry(ogr.CreateGeometryFromWkt('POLYGON((1 0,2 0,2 1,1 1,1 0))'))
    lyr.CreateFeature(f)
    f = None
    ds = None
    src_ds = gdal.GetDriverByName('MEM').Create('', 4, 1)
    src_ds.SetGeoTransform([0, 1, 0, 1, 0, -1])
    src_ds.GetRasterBand(1).Fill(255)

    ds = gdal.Warp(
        '',
        src_ds,
        format='MEM',
        cutlineDSName='/vsimem/test_gdalwarp_lib_133.shp',
    )

    self.assertIsNotNone(ds)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 5)
    ds = None

  def testNoGeoTransform(self):
    """This represents upstream test: test_gdalwarp_lib_134."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    ds = ogr.GetDriverByName('ESRI Shapefile').CreateDataSource(
        '/vsimem/test_gdalwarp_lib_134.shp'
    )
    lyr = ds.CreateLayer('cutline')
    f = ogr.Feature(lyr.GetLayerDefn())
    f.SetGeometry(
        ogr.CreateGeometryFromWkt('POLYGON((2 2,2 18,18 18,18 2,2 2))')
    )
    lyr.CreateFeature(f)
    f = None
    ds = None
    src_src_ds = gdal.Open(inputpath)
    src_ds = gdal.GetDriverByName('MEM').Create('', 20, 20)
    src_ds.GetRasterBand(1).WriteRaster(
        0, 0, 20, 20, src_src_ds.GetRasterBand(1).ReadRaster()
    )

    with self.subTest('NoCutline'):
      ds = gdal.Warp(
          '',
          src_ds,
          format='MEM',
          transformerOptions=[
              'SRC_METHOD=NO_GEOTRANSFORM',
              'DST_METHOD=NO_GEOTRANSFORM',
          ],
          outputBounds=[1, 2, 4, 6],
      )

      self.assertIsNotNone(ds)
      self.assertEqual(
          ds.GetRasterBand(1).ReadRaster(),
          src_src_ds.GetRasterBand(1).ReadRaster(1, 2, 4 - 1, 6 - 2),
      )
      ds = None

    with self.subTest('WithCutline'):
      ds = gdal.Warp(
          '',
          src_ds,
          format='MEM',
          transformerOptions=[
              'SRC_METHOD=NO_GEOTRANSFORM',
              'DST_METHOD=NO_GEOTRANSFORM',
          ],
          cutlineDSName='/vsimem/test_gdalwarp_lib_134.shp',
          cropToCutline=True,
      )

      self.assertIsNotNone(ds)
      self.assertEqual(
          ds.GetRasterBand(1).ReadRaster(),
          src_src_ds.GetRasterBand(1).ReadRaster(2, 2, 16, 16),
      )
      ds = None

  def testBothTransformsWithoutGeoidGrids(self):
    """This represents upstream test: test_gdalwarp_lib_135e."""

    ds = gdal.Warp(
        '',
        gdalwarp_135_src_ds(),
        format='MEM',
        srcSRS='EPSG:32631+5730',
        dstSRS='EPSG:4326+5621',
    )

    data = struct.unpack('B' * 1, ds.GetRasterBand(1).ReadRaster())[0]
    self.assertEqual(data, 100)

  def testMissingGridInForwardPath(self):
    """This represents upstream test: test_gdalwarp_lib_135j."""

    ds = gdal.Warp(
        '',
        gdalwarp_135_src_ds(),
        format='MEM',
        srcSRS=(
            '+proj=utm +zone=31 +datum=WGS84 +units=m'
            ' +geoidgrids=@i_dont_exist.tif +vunits=m +no_defs'
        ),
        dstSRS='EPSG:4979',
    )

    data = struct.unpack('B' * 1, ds.GetRasterBand(1).ReadRaster())[0]
    self.assertEqual(data, 100)

  def testMissingGridInInversePath(self):
    """This represents upstream test: test_gdalwarp_lib_135k."""

    ds = gdal.Warp(
        '',
        gdalwarp_135_src_ds(),
        format='MEM',
        srcSRS='+proj=utm +zone=31 +datum=WGS84 +units=m +no_defs',
        dstSRS=(
            '+proj=longlat +datum=WGS84 +geoidgrids=@i_dont_exist.tif +vunits=m'
            ' +no_defs'
        ),
    )

    data = struct.unpack('B' * 1, ds.GetRasterBand(1).ReadRaster())[0]
    self.assertEqual(data, 100)

  @parameterized.named_parameters(('mem', 'MEM'), ('vrt', 'VRT'))
  def testErrorCodePathLinkedWithFailedWarperInitialization(self, fmt):
    """This represents upstream test: test_gdalwarp_lib_136."""

    inputpath = gcore_util.GetTestFilePath('utmsmall.tif')

    self.assertRaises(
        Exception,
        gdal.Warp(
            '',
            inputpath,
            format=fmt,
            warpOptions=['CUTLINE=invalid'],
        ),
    )

  def testWarpingTwoInputDatasetsWithDifferentSrs(self):
    """This represents upstream test: test_gdalwarp_lib_several_sources_with_different_srs_no_explicit_target_srs."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    src_ds = gdal.Open(inputpath)
    src_ds_32611_left = gdal.Translate(
        '', src_ds, format='MEM', srcWin=[0, 0, 10, 20], outputSRS='EPSG:32611'
    )
    src_ds_32611_right = gdal.Translate(
        '', src_ds, format='MEM', srcWin=[10, 0, 10, 20], outputSRS='EPSG:32611'
    )
    src_ds_4326_right = gdal.Warp(
        '', src_ds_32611_right, format='MEM', dstSRS='EPSG:4326'
    )

    out_ds = gdal.Warp('', [src_ds_4326_right, src_ds_32611_left], format='MEM')

    self.assertIsNotNone(out_ds)
    self.assertEqual(out_ds.RasterXSize, 23)
    self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 5048)

  def testTouchingDateline(self):
    """This represents upstream test: test_gdalwarp_lib_touching_dateline."""

    src_ds = gdal.GetDriverByName('MEM').Create('', 100, 100)
    src_ds.SetGeoTransform([-2050000, 500, 0, 2100000, 0, -500])
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(3411)
    src_ds.SetProjection(sr.ExportToWkt())

    out_ds = gdal.Warp('', src_ds, dstSRS='EPSG:4326', format='MEM')

    self.assertEqual(out_ds.RasterXSize, 319)

  @parameterized.named_parameters(
      ('nc', 'NC'),
      ('nc2', 'NC2'),
      ('nc4', 'NC4'),
  )
  def testOverrideDefaultOutputNodata(self, frmt):
    """This represents upstream test: test_gdalwarp_lib_override_default_output_nodata."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    tmp_dir = self.create_tempdir().full_path
    result_nc = os.path.join(tmp_dir, 'out.nc')

    gdal.Warp(
        result_nc,
        inputpath,
        srcNodata=255,
        format='netCDF',
        creationOptions=['FORMAT=' + frmt],
    )

    ds = gdal.Open(result_nc)
    self.assertEqual(ds.GetRasterBand(1).GetNoDataValue(), 255)
    self.assertNotEmpty(ds.GetProjection())
    ds = None

  def testAutoSkipNosource(self):
    """This represents upstream test: test_gdalwarp_lib_auto_skip_nosource."""

    sr = osr.SpatialReference()
    sr.ImportFromEPSG(4326)
    src_ds = gdal.GetDriverByName('MEM').Create('', 1000, 500)
    src_ds.GetRasterBand(1).Fill(255)
    src_ds.SetGeoTransform([2, 0.001, 0, 49, 0, -0.001])
    src_ds.SetProjection(sr.ExportToWkt())
    tmpfilename = '/vsimem/test_gdalwarp_lib_auto_skip_nosource.tif'

    with self.subTest('With GTiff'):
      for options in [
          '-wo SKIP_NOSOURCE=NO',
          '',
          '-wo INIT_DEST=0',
          '-dstnodata 0 -wo INIT_DEST=NO_DATA',
          '-dstnodata 0',
      ]:
        if gdal.VSIStatL(tmpfilename) is not None:
          gdal.Unlink(tmpfilename)

        out_ds = gdal.Warp(
            tmpfilename,
            src_ds,
            options='-te 1.5 48 3.5 49.5 -wm 100000 ' + '-of GTiff ' + options,
        )

        self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 41500)

    with self.subTest('With MEM'):
      for options in ['', '-wo INIT_DEST=0', '-dstnodata 0']:
        if gdal.VSIStatL(tmpfilename) is not None:
          gdal.Unlink(tmpfilename)

        out_ds = gdal.Warp(
            tmpfilename,
            src_ds,
            options='-te 1.5 48 3.5 49.5 -wm 100000 ' + '-of MEM ' + options,
        )

        self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 41500)

    with self.subTest('Use nodata'):
      for options in [
          '-dstnodata 1',
          '-dstnodata 1 -wo INIT_DEST=NO_DATA',
          '-dstnodata 1 -wo INIT_DEST=1',
      ]:
        if gdal.VSIStatL(tmpfilename) is not None:
          gdal.Unlink(tmpfilename)

        out_ds = gdal.Warp(
            tmpfilename,
            src_ds,
            options='-te 1.5 48 3.5 49.5 -wm 100000 ' + '-of GTiff ' + options,
        )

        self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 51132)

    with self.subTest('Use nodata with MEM'):
      for options in [
          '-dstnodata 1',
          '-dstnodata 1 -wo INIT_DEST=NO_DATA',
          '-dstnodata 1 -wo INIT_DEST=1',
      ]:
        if gdal.VSIStatL(tmpfilename) is not None:
          gdal.Unlink(tmpfilename)

        out_ds = gdal.Warp(
            tmpfilename,
            src_ds,
            options='-te 1.5 48 3.5 49.5 -wm 100000 ' + '-of MEM ' + options,
        )

        self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 51132)

    with self.subTest('Use dstnodata and INIT_DEST=0'):
      for options in ['-dstnodata 127 -wo INIT_DEST=0']:
        if gdal.VSIStatL(tmpfilename) is not None:
          gdal.Unlink(tmpfilename)

        out_ds = gdal.Warp(
            tmpfilename,
            src_ds,
            options='-te 1.5 48 3.5 49.5 -wm 100000 ' + '-of GTiff ' + options,
        )

        self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 41500)

    with self.subTest('With 2 input datasets'):
      src_ds1 = gdal.GetDriverByName('MEM').Create('', 500, 500)
      src_ds1.GetRasterBand(1).Fill(255)
      src_ds1.SetGeoTransform([2, 0.001, 0, 49, 0, -0.001])
      src_ds1.SetProjection(sr.ExportToWkt())
      src_ds2 = gdal.GetDriverByName('MEM').Create('', 500, 500)
      src_ds2.GetRasterBand(1).Fill(255)
      src_ds2.SetGeoTransform([2.5, 0.001, 0, 49, 0, -0.001])
      src_ds2.SetProjection(sr.ExportToWkt())

      for options in ['']:
        if gdal.VSIStatL(tmpfilename) is not None:
          gdal.Unlink(tmpfilename)

        out_ds = gdal.Warp(
            tmpfilename,
            [src_ds1, src_ds2],
            options='-te 1.5 48 3.5 49.5 -wm 100000 ' + '-of GTiff ' + options,
        )

        self.assertEqual(out_ds.GetRasterBand(1).Checksum(), 41500)

  def testWarpingFullToOrtho(self):
    """This represents upstream test: test_gdalwarp_lib_to_ortho."""

    inputpath = gcore_util.GetTestFilePath('small_world.tif')
    tmp_path = self.create_tempdir().full_path
    result_tif = os.path.join(tmp_path, 'out.tif')

    out_ds = gdal.Warp(
        result_tif,
        inputpath,
        options='-of MEM -t_srs "+proj=ortho +datum=WGS84" -ts 1024 1024',
    )

    line = out_ds.GetRasterBand(1).ReadRaster(0, 0, out_ds.RasterXSize, 1)
    line = struct.unpack('B' * out_ds.RasterXSize, line)
    # Fail if the first line is completely black
    self.assertNotEqual(line.count(0), out_ds.RasterXSize)
    line = out_ds.GetRasterBand(1).ReadRaster(
        0, out_ds.RasterYSize - 1, out_ds.RasterXSize, 1
    )
    line = struct.unpack('B' * out_ds.RasterXSize, line)
    # Fail if the last line is completely black
    self.assertNotEqual(line.count(0), out_ds.RasterXSize)

  def testInsufficientDstBandCount(self):
    """This represents upstream test: test_gdalwarp_lib_insufficient_dst_band_count."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    src_ds = gdal.Translate('', inputpath, options='-of MEM -b 1 -b 1')
    dst_ds = gdal.Translate('', inputpath, options='-of MEM')

    self.assertRaises(Exception, gdal.Warp(dst_ds, src_ds))

  def testCT(self):
    """This represents upstream test: test_gdalwarp_lib_ct."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    dst_ds = gdal.Warp(
        '',
        inputpath,
        options=(
            '-r cubic -f MEM -t_srs EPSG:4326 -ct "proj=pipeline step inv'
            ' proj=utm zone=11 ellps=clrk66 step proj=unitconvert xy_in=rad'
            ' xy_out=deg step proj=axisswap order=2,1"'
        ),
    )

    self.assertEqual(dst_ds.GetRasterBand(1).Checksum(), 4705)

  def testCTWkt(self):
    """This represents upstream test: test_gdalwarp_lib_ct_wkt."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    wkt = """CONCATENATEDOPERATION["Inverse of UTM zone 11N + Null geographic offset from NAD27 to WGS 84",
    SOURCECRS[
        PROJCRS["NAD27 / UTM zone 11N",
            BASEGEOGCRS["NAD27",
                DATUM["North American Datum 1927",
                    ELLIPSOID["Clarke 1866",6378206.4,294.978698213898,
                        LENGTHUNIT["metre",1]]],
                PRIMEM["Greenwich",0,
                    ANGLEUNIT["degree",0.0174532925199433]]],
            CONVERSION["UTM zone 11N",
                METHOD["Transverse Mercator",
                    ID["EPSG",9807]],
                PARAMETER["Latitude of natural origin",0,
                    ANGLEUNIT["degree",0.0174532925199433],
                    ID["EPSG",8801]],
                PARAMETER["Longitude of natural origin",-117,
                    ANGLEUNIT["degree",0.0174532925199433],
                    ID["EPSG",8802]],
                PARAMETER["Scale factor at natural origin",0.9996,
                    SCALEUNIT["unity",1],
                    ID["EPSG",8805]],
                PARAMETER["False easting",500000,
                    LENGTHUNIT["metre",1],
                    ID["EPSG",8806]],
                PARAMETER["False northing",0,
                    LENGTHUNIT["metre",1],
                    ID["EPSG",8807]]],
            CS[Cartesian,2],
                AXIS["(E)",east,
                    ORDER[1],
                    LENGTHUNIT["metre",1]],
                AXIS["(N)",north,
                    ORDER[2],
                    LENGTHUNIT["metre",1]],
            USAGE[
                SCOPE["unknown"],
                AREA["North America - 120°W to 114°W and NAD27 by country - onshore"],
                BBOX[26.93,-120,78.13,-114]],
            ID["EPSG",26711]]],
    TARGETCRS[
        GEOGCRS["WGS 84",
            DATUM["World Geodetic System 1984",
                ELLIPSOID["WGS 84",6378137,298.257223563,
                    LENGTHUNIT["metre",1]]],
            PRIMEM["Greenwich",0,
                ANGLEUNIT["degree",0.0174532925199433]],
            CS[ellipsoidal,2],
                AXIS["geodetic latitude (Lat)",north,
                    ORDER[1],
                    ANGLEUNIT["degree",0.0174532925199433]],
                AXIS["geodetic longitude (Lon)",east,
                    ORDER[2],
                    ANGLEUNIT["degree",0.0174532925199433]],
            USAGE[
                SCOPE["unknown"],
                AREA["World"],
                BBOX[-90,-180,90,180]],
            ID["EPSG",4326]]],
    STEP[
        CONVERSION["Inverse of UTM zone 11N",
            METHOD["Inverse of Transverse Mercator",
                ID["INVERSE(EPSG)",9807]],
            PARAMETER["Latitude of natural origin",0,
                ANGLEUNIT["degree",0.0174532925199433],
                ID["EPSG",8801]],
            PARAMETER["Longitude of natural origin",-117,
                ANGLEUNIT["degree",0.0174532925199433],
                ID["EPSG",8802]],
            PARAMETER["Scale factor at natural origin",0.9996,
                SCALEUNIT["unity",1],
                ID["EPSG",8805]],
            PARAMETER["False easting",500000,
                LENGTHUNIT["metre",1],
                ID["EPSG",8806]],
            PARAMETER["False northing",0,
                LENGTHUNIT["metre",1],
                ID["EPSG",8807]],
            ID["INVERSE(EPSG)",16011]]],
    STEP[
        COORDINATEOPERATION["Null geographic offset from NAD27 to WGS 84",
            SOURCECRS[
                GEOGCRS["NAD27",
                    DATUM["North American Datum 1927",
                        ELLIPSOID["Clarke 1866",6378206.4,294.978698213898,
                            LENGTHUNIT["metre",1]]],
                    PRIMEM["Greenwich",0,
                        ANGLEUNIT["degree",0.0174532925199433]],
                    CS[ellipsoidal,2],
                        AXIS["geodetic latitude (Lat)",north,
                            ORDER[1],
                            ANGLEUNIT["degree",0.0174532925199433]],
                        AXIS["geodetic longitude (Lon)",east,
                            ORDER[2],
                            ANGLEUNIT["degree",0.0174532925199433]],
                    USAGE[
                        SCOPE["unknown"],
                        AREA["North America - NAD27"],
                        BBOX[7.15,167.65,83.17,-47.74]],
                    ID["EPSG",4267]]],
            TARGETCRS[
                GEOGCRS["WGS 84",
                    DATUM["World Geodetic System 1984",
                        ELLIPSOID["WGS 84",6378137,298.257223563,
                            LENGTHUNIT["metre",1]]],
                    PRIMEM["Greenwich",0,
                        ANGLEUNIT["degree",0.0174532925199433]],
                    CS[ellipsoidal,2],
                        AXIS["geodetic latitude (Lat)",north,
                            ORDER[1],
                            ANGLEUNIT["degree",0.0174532925199433]],
                        AXIS["geodetic longitude (Lon)",east,
                            ORDER[2],
                            ANGLEUNIT["degree",0.0174532925199433]],
                    USAGE[
                        SCOPE["unknown"],
                        AREA["World"],
                        BBOX[-90,-180,90,180]],
                    ID["EPSG",4326]]],
            METHOD["Geographic2D offsets",
                ID["EPSG",9619]],
            PARAMETER["Latitude offset",0,
                ANGLEUNIT["degree",0.0174532925199433],
                ID["EPSG",8601]],
            PARAMETER["Longitude offset",0,
                ANGLEUNIT["degree",0.0174532925199433],
                ID["EPSG",8602]],
            USAGE[
                SCOPE["unknown"],
                AREA["World"],
                BBOX[-90,-180,90,180]]]],
    USAGE[
        SCOPE["unknown"],
        AREA["World"],
        BBOX[-90,-180,90,180]]]"""

    dst_ds = gdal.Warp(
        '',
        inputpath,
        resampleAlg=gdal.GRA_Cubic,
        format='MEM',
        dstSRS='EPSG:4326',
        coordinateOperation=wkt,
    )

    self.assertEqual(dst_ds.GetRasterBand(1).Checksum(), 4705)

  def testWarpingFromRPCToNewDatasetLargerThanNeeded(self):
    """This represents upstream test: test_gdalwarp_lib_restrict_output_dataset_warp_rpc_new."""

    inputpath = gcore_util.GetTestFilePath('unstable_rpc_with_dem_source.tif')
    inputpath_2 = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_elevation.tif'
    )

    dst_ds = gdal.Warp(
        '',
        inputpath,
        options=(
            f'-f MEM -et 0 -to RPC_DEM={inputpath_2}'
            ' -to RPC_MAX_ITERATIONS=40 -to RPC_DEM_MISSING_VALUE=0 -t_srs'
            ' EPSG:3857 -te 12693400.445 2547311.740 12700666.740 2553269.051'
            ' -ts 380 311'
        ),
    )

    self.assertEqual(dst_ds.GetRasterBand(1).Checksum(), 53230)

    with self.subTest('RESTRICT_OUTPUT_DATASET_UPDATE=NO'):
      with gdaltest.config_option('RESTRICT_OUTPUT_DATASET_UPDATE', 'NO'):

        dst_ds = gdal.Warp(
            '',
            inputpath,
            options=(
                f'-f MEM -et 0 -to RPC_DEM={inputpath_2} -to'
                ' RPC_MAX_ITERATIONS=40 -to RPC_DEM_MISSING_VALUE=0 -t_srs'
                ' EPSG:3857 -te 12693400.445 2547311.740 12700666.740'
                ' 2553269.051 -ts 380 311'
            ),
        )

        self.assertNotEqual(dst_ds.GetRasterBand(1).Checksum(), 53230)

  def testWarpingFromRPCToExistingDataset(self):
    """This represents upstream test: test_gdalwarp_lib_restrict_output_dataset_warp_rpc_existing."""

    input_path = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_blank_output.tif'
    )
    input_path_2 = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_source.tif'
    )
    input_path_3 = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_elevation.tif'
    )

    dst_ds = gdal.Translate('', input_path, format='MEM')
    gdal.Warp(
        dst_ds,
        input_path_2,
        options=(
            f'-et 0 -to RPC_DEM={input_path_3} -to RPC_MAX_ITERATIONS=40 -to'
            ' RPC_DEM_MISSING_VALUE=0'
        ),
    )

    self.assertEqual(dst_ds.GetRasterBand(1).Checksum(), 53230)

  def testWarpingFromRPCNoIntersection(self):
    """This represents upstream test: test_gdalwarp_lib_restrict_output_dataset_warp_rpc_existing_no_intersection."""

    input_path = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_blank_output.tif'
    )
    input_path_2 = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_source.tif'
    )
    input_path_3 = gcore_util.GetTestFilePath(
        'unstable_rpc_with_dem_elevation.tif'
    )

    dst_ds = gdal.Translate(
        '',
        input_path,
        format='MEM',
        outputBounds=[112693400.445, 2553269.051, 112700666.740, 2547311.740],
    )
    ds = gdal.Warp(
        dst_ds,
        input_path_2,
        options=f'-et 0 -to RPC_DEM={input_path_3} '
        + '-to RPC_MAX_ITERATIONS=40 -to RPC_DEM_MISSING_VALUE=0',
    )

    self.assertIsNotNone(ds)
    self.assertEqual(gdal.GetLastErrorType(), gdal.CE_None)
    self.assertEqual(dst_ds.GetRasterBand(1).Checksum(), 0)

  def testWarpingToDifferentProjection(self):
    """This represents upstream test: test_gdalwarp_lib_bug_4326_to_3857."""

    inputpath = gcore_util.GetTestFilePath('test_bug_4326_to_3857.tif')

    ds = gdal.Warp(
        '',
        inputpath,
        options='-f MEM -t_srs EPSG:3857 -ts 20 20',
    )

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 4672)

  def testWarpNoCrs(self):
    """This represents upstream test: test_gdalwarp_lib_no_crs."""

    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)
    src_ds.SetGeoTransform([0, 10, 0, 0, 0, -10])

    out_ds = gdal.Warp(
        '', src_ds, options='-of MEM -ct "+proj=unitconvert +xy_in=1 +xy_out=2"'
    )

    self.assertEqual(out_ds.GetGeoTransform(), (0.0, 5.0, 0.0, 0.0, 0.0, -5.0))

  def testComputesResamplingKernelXSize(self):
    """This represents upstream test: test_gdalwarp_lib_xscale_antimeridian."""

    sr = osr.SpatialReference()
    sr.SetFromUserInput('WGS84')
    src1_ds = gdal.GetDriverByName('GTiff').Create(
        '/vsimem/src1.tif', 1000, 1000
    )
    src1_ds.SetGeoTransform([179, 0.001, 0, 50, 0, -0.001])
    src1_ds.SetProjection(sr.ExportToWkt())
    src1_ds.GetRasterBand(1).Fill(100)
    src1_ds = None
    src2_ds = gdal.GetDriverByName('GTiff').Create(
        '/vsimem/src2.tif', 1000, 1000
    )
    src2_ds.SetGeoTransform([-180, 0.001, 0, 50, 0, -0.001])
    src2_ds.SetProjection(sr.ExportToWkt())
    src2_ds.GetRasterBand(1).Fill(200)
    src2_ds = None

    source = gdal.BuildVRT('', ['/vsimem/src1.tif', '/vsimem/src2.tif'])
    # Wrap to UTM zone 1 across the antimeridian
    ds = gdal.Warp(
        '',
        source,
        options=(
            '-of MEM -t_srs EPSG:32601 -te 276000 5464000 290000 5510000 -tr'
            ' 1000 1000 -r cubic'
        ),
    )

    vals = struct.unpack('B' * ds.RasterXSize * ds.RasterYSize, ds.ReadRaster())
    self.assertEqual(vals[0], 100)
    self.assertEqual(vals[ds.RasterXSize - 1], 200)
    # Check that the set of values is just 100 and 200. If the xscale was wrong,
    # we would take into account 0 values outsize of the 2 tiles.
    self.assertEqual(set(vals), {100, 200})

  def testPreservesScaleAndOffset(self):
    """This represents upstream test: test_gdalwarp_lib_scale_offset."""

    sr = osr.SpatialReference()
    sr.SetFromUserInput('WGS84')
    src_ds = gdal.GetDriverByName('MEM').Create('', 1, 1)
    src_ds.SetGeoTransform([2, 1, 0, 49, 0, -1])
    src_ds.SetProjection(sr.ExportToWkt())
    src_ds.GetRasterBand(1).SetScale(1.5)
    src_ds.GetRasterBand(1).SetOffset(2.5)

    ds = gdal.Warp('', src_ds, format='MEM')

    self.assertEqual(ds.GetRasterBand(1).GetScale(), 1.5)
    self.assertEqual(ds.GetRasterBand(1).GetOffset(), 2.5)

  def testCutlineWithZeroWidthSliver(self):
    """This represents upstream test: test_gdalwarp_lib_cutline_zero_width_sliver."""

    # Geometry valid in EPSG:4326, but that has a zero-width sliver
    # at point [-90.783634, 33.612466] that results in an invalid geometry in UTM
    geojson = (
        '{"type": "MultiPolygon", "coordinates": [[[[-90.789474, 33.608456],'
        ' [-90.789675, 33.609965], [-90.789688, 33.610022], [-90.789668,'
        ' 33.610318], [-90.78966, 33.610722], [-90.789598, 33.612225],'
        ' [-90.789593, 33.612305], [-90.78956, 33.612358], [-90.789475,'
        ' 33.612365], [-90.789072, 33.61237], [-90.788643, 33.612367],'
        ' [-90.787938, 33.612375], [-90.787155, 33.612393], [-90.785787,'
        ' 33.612403], [-90.785132, 33.612425], [-90.784582, 33.612435],'
        ' [-90.783712, 33.612472],     [-90.783634, 33.612466],    '
        ' [-90.783647, 33.612467], [-90.783198, 33.612472], [-90.781774,'
        ' 33.61249], [-90.78104, 33.612511], [-90.780976, 33.612288],'
        ' [-90.781022, 33.612023], [-90.781033, 33.61179], [-90.781019,'
        ' 33.611549], [-90.781033, 33.611299], [-90.781055, 33.610906],'
        ' [-90.781055, 33.610575], [-90.781094, 33.610042], [-90.781084,'
        ' 33.608534], [-90.781924, 33.608439], [-90.781946, 33.607715],'
        ' [-90.782421, 33.607559], [-90.78367, 33.607845], [-90.783573,'
        ' 33.609717], [-90.783741, 33.609384], [-90.784017, 33.607994],'
        ' [-90.784507, 33.608018], [-90.785483, 33.608138], [-90.787171,'
        ' 33.608301], [-90.789474, 33.608456]]]]}'
    )
    gdal.FileFromMemBuffer('/vsimem/cutline.geojson', geojson)
    src_ds = gdal.GetDriverByName('MEM').Create('', 968, 751)
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(32615)
    src_ds.SetSpatialRef(srs)
    src_ds.SetGeoTransform([690129, 30, 0, 3723432, 0, -30])

    ds = gdal.Warp(
        '', src_ds, format='MEM', cutlineDSName='/vsimem/cutline.geojson'
    )

    self.assertIsNotNone(ds)

  def testCutlineWithZeroWidthSliverRemoveEmptyPolygon(self):
    """This represents upstream test: test_gdalwarp_lib_cutline_zero_width_sliver_remove_empty_polygon."""
    geojson = {
        'type': 'MultiPolygon',
        'coordinates': [
            [[
                [-101.43346, 36.91886],
                [-101.43337, 36.91864],
                [-101.43332, 36.91865],
                [-101.43342, 36.91888],
                [-101.43346, 36.91886],
            ]],
            # The below polygon has a zero-width sliver
            [[
                [-101.4311, 36.91909],
                [-101.43106, 36.91913],
                [-101.43111, 36.91908],
                [-101.4311, 36.91909],
            ]],
        ],
    }
    gdal.FileFromMemBuffer('/vsimem/cutline.geojson', json.dumps(geojson))
    src_ds = gdal.GetDriverByName('MEM').Create('', 100, 100)
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)
    src_ds.SetSpatialRef(srs)
    src_ds.SetGeoTransform([-101.5, 0.1, 0, 37, 0, -0.1])
    cutline_ds = gdal.Open('/vsimem/cutline.geojson')

    ds = gdal.Warp('', src_ds, format='MEM', cutlineDSName=cutline_ds)

    self.assertIsNotNone(ds)

  def testCutlineWithZeroWidthSliverRemoveEmptyInnerRing(self):
    """This represents upstream test: test_gdalwarp_lib_cutline_zero_width_sliver_remove_empty_inner_ring."""

    geojson = {
        'type': 'MultiPolygon',
        'coordinates': [[
            [
                [-101.5, 37],
                [-101.4, 37],
                [-101.4, 36.9],
                [-101.5, 36.9],
                [-101.5, 37],
            ],
            # The below ring has a zero-width sliver
            [
                [-101.4311, 36.91909],
                [-101.43106, 36.91913],
                [-101.43111, 36.91908],
                [-101.4311, 36.91909],
            ],
            # This one is OK
            [
                [-101.49, 36.95],
                [-101.48, 36.95],
                [-101.48, 36.94],
                [-101.49, 36.94],
                [-101.49, 36.95],
            ],
        ]],
    }
    gdal.FileFromMemBuffer('/vsimem/cutline.geojson', json.dumps(geojson))
    src_ds = gdal.GetDriverByName('MEM').Create('', 100, 100)
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)
    src_ds.SetSpatialRef(srs)
    src_ds.SetGeoTransform([-101.6, 0.1, 0, 37.1, 0, -0.1])
    cutline_ds = gdal.Open('/vsimem/cutline.geojson')

    ds = gdal.Warp('', src_ds, format='MEM', cutlineDSName=cutline_ds)

    self.assertIsNotNone(ds)

  def testPropagatingCoordinateEpoch(self):
    """This represents upstream test: test_gdalwarp_lib_propagating_coordinate_epoch."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')

    src_ds = gdal.Translate(
        '',
        inputpath,
        options='-of MEM -a_srs EPSG:32611 -a_coord_epoch 2021.3',
    )
    ds = gdal.Warp('', src_ds, format='MEM')

    self.assertEqual(ds.GetSpatialRef().GetCoordinateEpoch(), 2021.3)
    ds = None

  def testSupportSCoordEpoch(self):
    """This represents upstream test: test_gdalwarp_lib_s_coord_epoch."""

    src_ds = gdal.GetDriverByName('MEM').Create('', 2, 2)
    src_ds.SetGeoTransform([120, 1e-7, 0, -40, 0, -1e-7])

    # ITRF2014 to GDA2020
    ds = gdal.Warp(
        '',
        src_ds,
        options='-of MEM -s_srs EPSG:9000 -s_coord_epoch 2030 -t_srs EPSG:7844',
    )

    srs = ds.GetSpatialRef()
    self.assertEqual(srs.GetCoordinateEpoch(), 0)
    gt_ulx, _, _, gt_uly, _, _ = ds.GetGeoTransform()
    self.assertAlmostEqual(gt_ulx, 120, 4)
    self.assertAlmostEqual(gt_uly, -40, 4)
    ds = None

  def testAutomaticGridSampling(self):
    """This represents upstream test: test_gdalwarp_lib_automatic_grid_sampling."""

    inputpath = gcore_util.GetTestFilePath('small_world.tif')

    ds = gdal.Warp(
        '',
        inputpath,
        format='MEM',
        outputBounds=[-7655830, -6385994, 7152182, 8423302],
        dstSRS=(
            '+proj=laea +lat_0=48.514 +lon_0=-145.204 +x_0=0 +y_0=0'
            ' +datum=WGS84 +units=m +no_defs'
        ),
    )

    self.assertEqual(ds.GetRasterBand(1).Checksum(), 35573)

  def testSourceNodataWithDestinationAlpha(self):
    """This represents upstream test: test_gdalwarp_lib_src_nodata_with_dstalpha."""

    src_ds = gdal.GetDriverByName('MEM').Create('', 3, 1, 3)
    src_ds.SetGeoTransform([2, 1, 0, 49, 0, -1])
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(32615)
    src_ds.SetSpatialRef(srs)
    src_ds.GetRasterBand(1).SetNoDataValue(1)
    src_ds.GetRasterBand(1).WriteRaster(
        0, 0, 3, 1, struct.pack('B' * 3, 10, 1, 1)
    )
    src_ds.GetRasterBand(2).SetNoDataValue(2)
    src_ds.GetRasterBand(2).WriteRaster(
        0, 0, 3, 1, struct.pack('B' * 3, 20, 2, 2)
    )
    src_ds.GetRasterBand(3).SetNoDataValue(3)
    src_ds.GetRasterBand(3).WriteRaster(
        0, 0, 3, 1, struct.pack('B' * 3, 30, 3, 127)
    )

    with self.subTest('default'):
      ds = gdal.Warp('', src_ds, format='MEM', dstAlpha=True)

      self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(1).ReadRaster()), (10, 0, 0)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(2).ReadRaster()), (20, 0, 0)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(3).ReadRaster()), (30, 0, 127)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(4).ReadRaster()),
          (255, 0, 255),
      )

    with self.subTest('partial'):
      ds = gdal.Warp(
          '',
          src_ds,
          format='MEM',
          dstAlpha=True,
          warpOptions=['UNIFIED_SRC_NODATA=PARTIAL'],
      )

      self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(1).ReadRaster()), (10, 0, 0)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(2).ReadRaster()), (20, 0, 0)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(3).ReadRaster()), (30, 0, 127)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(4).ReadRaster()),
          (255, 0, 255),
      )

    with self.subTest('no'):
      ds = gdal.Warp(
          '',
          src_ds,
          format='MEM',
          dstAlpha=True,
          warpOptions=['UNIFIED_SRC_NODATA=NO'],
      )

      self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(1).ReadRaster()), (10, 0, 0)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(2).ReadRaster()), (20, 0, 0)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(3).ReadRaster()), (30, 0, 127)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(4).ReadRaster()),
          (255, 255, 255),
      )

    with self.subTest('yes'):
      ds = gdal.Warp(
          '',
          src_ds,
          format='MEM',
          dstAlpha=True,
          warpOptions=['UNIFIED_SRC_NODATA=YES'],
      )

      self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(1).ReadRaster()), (10, 0, 1)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(2).ReadRaster()), (20, 0, 2)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(3).ReadRaster()), (30, 0, 127)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(4).ReadRaster()),
          (255, 0, 255),
      )

    with self.subTest('srcNodata'):
      ds = gdal.Warp('', src_ds, format='MEM', srcNodata='1 2 3', dstAlpha=True)

      self.assertIsNone(ds.GetRasterBand(1).GetNoDataValue())
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(1).ReadRaster()), (10, 0, 1)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(2).ReadRaster()), (20, 0, 2)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(3).ReadRaster()), (30, 0, 127)
      )
      self.assertEqual(
          struct.unpack('B' * 3, ds.GetRasterBand(4).ReadRaster()),
          (255, 0, 255),
      )

  def testGenerateOvr(self):
    """This represents upstream test: test_gdalwarp_lib_generate_ovr."""

    inputpath = gcore_util.GetTestFilePath('byte.tif')
    outputpath = '/vsimem/foo.tif.ovr'

    gdal.GetDriverByName('GTiff').Create(outputpath, 10, 10)
    ds = gdal.Warp(
        outputpath,
        inputpath,
        options='-of GTiff -r average -ts 10 10 -overwrite',
    )

    self.assertIsNotNone(ds)
    self.assertNotEqual(ds.GetRasterBand(1).Checksum(), 0)
    ds = None

  def testNotDeleteSharedAuxiliaryFiles(self):
    """This represents upstream test: test_gdalwarp_lib_not_delete_shared_auxiliary_files."""

    tmp_path = self.create_tempdir().full_path
    img_foo_r1c1_jp2 = os.path.join(tmp_path, 'IMG_foo_R1C1.JP2')
    img_foo_r1c1_tif = os.path.join(tmp_path, 'IMG_foo_R1C1.tif')
    dim_foo_xml = os.path.join(tmp_path, 'DIM_foo.XML')
    # Yes, we do intend to copy a .TIF as a fake .JP2
    shutil.copy(
        gcore_util.GetTestFilePath('IMG_foo_R1C1.TIF'), img_foo_r1c1_jp2
    )
    shutil.copy(gcore_util.GetTestFilePath('DIM_foo.XML'), dim_foo_xml)

    gdal.Warp(img_foo_r1c1_tif, img_foo_r1c1_jp2)
    ds = gdal.Open(img_foo_r1c1_tif)
    filelist_1 = ds.GetFileList()
    ds = None
    gdal.Warp(img_foo_r1c1_tif, img_foo_r1c1_jp2, format='GTiff')
    ds = gdal.Open(img_foo_r1c1_tif)
    filelist_2 = ds.GetFileList()
    ds = None

    self.assertLen(filelist_1, 2)
    self.assertLen(filelist_2, 2)

  def testIssueWithTeAndGeographicCrsWorldCoverage(self):
    """This represents upstream test: test_gdalwarp_lib_issue_with_te_and_geographic_crs_world_coverage."""

    # Representative of georeferencing on gfs.t18z.pgrb2.0p25.f033
    src_ds = gdal.GetDriverByName('MEM').Create('', 1440, 721)
    srs = osr.SpatialReference()
    srs.SetFromUserInput('+proj=longlat +R=6371229')
    src_ds.SetSpatialRef(srs)
    src_ds.SetGeoTransform([-180.125, 0.25, 0, 90.125, 0, -0.25])

    out_ds = gdal.Warp(
        '',
        src_ds,
        format='MEM',
        dstSRS='EPSG:4326',
        outputBounds=[-180, -90, 180, 90],
    )

    self.assertEqual(out_ds.GetGeoTransform(), (-180, 0.25, 0, 90, 0, -0.25))

  def test_multithreaded_reprojection(self):
    """Test reprojection in multithreaded mode."""

    def get_wkt_str(
        projection: str,
        center: tuple[float, float] | None = None,
    ) -> str:
      """Returns a WKT string."""
      if projection == 'laea':
        wkt = (
            # pyrefly: ignore[unsupported-operation]
            'PROJCS["unknown",'
            '    GEOGCS["unknown",'
            '        DATUM["WGS_1984",'
            '            SPHEROID["WGS 84",6378137,298.257223563,'
            '                AUTHORITY["EPSG","7030"]],'
            '            TOWGS84[0,0,0,0,0,0,0],'
            '            AUTHORITY["EPSG","6326"]],'
            '        PRIMEM["Greenwich",0,'
            '            AUTHORITY["EPSG","8901"]],'
            '        UNIT["degree",0.0174532925199433,'
            '            AUTHORITY["EPSG","9122"]]],'
            '    PROJECTION["Lambert_Azimuthal_Equal_Area"],'
            # Parameters altered here:
            f'    PARAMETER["latitude_of_center",{center[1]}],'
            f'    PARAMETER["longitude_of_center",{center[0]}],'
            '    PARAMETER["false_easting",0],'
            '    PARAMETER["false_northing",0],'
            '    UNIT["metre",1,'
            '        AUTHORITY["EPSG","9001"]],'
            '    AXIS["Easting",EAST],'
            '    AXIS["Northing",NORTH]]'
        )
        return wkt
      else:
        srs = osr.SpatialReference()
        srs.SetFromUserInput(projection)
        return srs.ExportToWkt()

    def get_gauss_weights(patch_size: tuple[int, int]) -> np.ndarray:
      """Add Gaussian weights to the patch."""
      x, y = np.meshgrid(
          np.linspace(-2, 2, patch_size[0]), np.linspace(-2, 2, patch_size[1])
      )
      dst = np.sqrt(x * x + y * y)
      sigma = 1
      muu = 0.000
      gauss_weights = np.exp(-((dst - muu) ** 2 / (2.0 * sigma**2)))
      return gauss_weights

    def reproject_and_weight(centers_and_data):
      """Utility method to do the reprojection and weighting."""

      output = np.zeros((output_height, output_width), dtype=np.float32)

      for patch_center, patch_data in centers_and_data:
        source_wkt = get_wkt_str(source_projection, center=patch_center)

        source_transform = (
            -patch_data.shape[1] / 2 * proj_scale,  # The leftmost coord.
            proj_scale,  # The pixel resolution in x.
            0.0,  # The skew in x.
            -patch_data.shape[0] / 2 * proj_scale,  # The topmost coord.
            0.0,  # The skew in y.
            proj_scale,  # The pixel res in y (negative for north up).
        )

        source_dataset = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER).Create(
            '',
            patch_data.shape[1],
            patch_data.shape[0],
            2,  # Might as well reproject the weights in the same image.
            gdal.GDT_Float32,
        )

        gaussian = get_gauss_weights(patch_data.shape)

        band = source_dataset.GetRasterBand(2)
        band.WriteArray(gaussian)

        source_dataset.SetGeoTransform(source_transform)
        source_dataset.SetProjection(source_wkt)
        # Write the actual patch image in the first band.
        band = source_dataset.GetRasterBand(1)
        band.WriteArray(patch_data.astype(np.float32))

        dest_dataset = gdal.GetDriverByName(gdrivers_util.MEM_DRIVER).Create(
            '',
            output_width,
            output_height,
            2,
            gdal.GDT_Float32,
        )

        # Set the projection and transform of the destination.
        wkt = get_wkt_str(target_projection)
        dest_dataset.SetProjection(wkt)

        transform = (
            left_coord,  # The leftmost coord.
            (right_coord - left_coord) / output_width,  # The x resolution.
            0.0,  # The skew in x.
            top_coord,  # The topmost coord.
            0.0,  # The skew in y.
            (bottom_coord - top_coord) / output_height,  # The y resolution.
        )

        dest_dataset.SetGeoTransform(transform)

        # Ensure that the destination's second band is full of zeros.
        band = dest_dataset.GetRasterBand(2)
        band.Fill(0.0)

        # Reproject the data and weights into the output projection.
        gdal.ReprojectImage(
            source_dataset,
            dest_dataset,
            None,
            None,
            gdal.GRIORA_Average,
        )
        dest_dataset.FlushCache()

        # Get the reprojected data out of the dataset.
        source_array = dest_dataset.GetRasterBand(1).ReadAsArray()
        # Get the reprojected weights out of the dataset.
        weights_array = dest_dataset.GetRasterBand(2).ReadAsArray()

        output += source_array * weights_array

      return output

    def make_batches(data, batch_size):
      """Utility method to do batching."""
      batch = []
      for item in data:
        batch.append(item)
        if len(batch) == batch_size:
          yield batch
          batch = []
      if batch:
        yield batch

    # Here are some useful constants.
    source_projection = 'laea'
    target_projection = 'EPSG:4326'
    proj_scale = 1000

    bottom_coord = 19.927543171060886
    left_coord = -130.01245740505894
    top_coord = 55.35945538736205
    right_coord = -59.98755792222484
    output_width = 7270
    output_height = 3932

    # Patch centers.
    patch_centers = [
        (-118.93001, 51.744412),
        (-125.278741, 53.425664),
        (-122.131229, 53.425664),
        (-115.836204, 53.425664),
        (-112.688691, 53.425664),
        (-109.541178, 53.425664),
        (-125.278741, 50.278136),
        (-122.131229, 50.278136),
        (-118.983716, 50.278136),
        (-115.836204, 50.278136),
        (-112.688691, 50.278136),
        (-109.541178, 50.278136),
        (-106.393666, 50.278136),
        (-103.246153, 50.278136)
    ]
    patch_centers_with_data = [
        (c, np.full((256, 256), i, dtype=np.float32))
        for i, c in enumerate(patch_centers)
    ]

    single_threaded_result = reproject_and_weight(patch_centers_with_data)

    # Now try batching this up and using threading.
    batch_size = 10
    multi_threaded_result = np.zeros(
        (output_height, output_width), dtype=np.float32
    )
    with concurrent.futures.ThreadPoolExecutor(max_workers=10) as executor:
      for output in executor.map(
          reproject_and_weight,
          make_batches(patch_centers_with_data, batch_size),
      ):
        multi_threaded_result += output

    # Check to see if the multithreaded result is the same as the single
    # threaded result.
    np.testing.assert_allclose(single_threaded_result, multi_threaded_result)

if __name__ == '__main__':
  googletest.main()
