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
# Copyright (c) 2004, Frank Warmerdam <warmerdam@pobox.com>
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

"""Test OGR handling of CSV files.

This is a port of the ogr_csv.py test file from:
  https://github.com/OSGeo/gdal/blob/836f84be6c247e47dd879ed53cae8f0f17dca81d/autotest/ogr/ogr_csv.py

Tests were ported from the upstream file with the help of LLMs.
"""

from collections.abc import Iterator, Sequence
import contextlib
import math

from osgeo import gdal
from osgeo import ogr
from osgeo import osr

from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

EXT = '.csv'

_PM_CODE_FIELD = 'PRIME_MERIDIAN_CODE'
_INFO_SOURCE_FIELD = 'INFORMATION_SOURCE'


def setUpModule() -> None:
  ogr_util.SetupTestEnv()


def _create_testcsvt(subdir: str = '') -> None:
  prefix = f'/vsimem/{subdir}/' if subdir else '/vsimem/'
  gdal.FileFromMemBuffer(
      f'{prefix}testcsvt.csv',
      'INTCOL,REALCOL,STRINGCOL,INTCOL2,REALCOL2,STRINGCOL2,'
      'DATETIME,DATE,TIME\n'
      '12,5.7,foo,12,5.7,foo,2008/12/25 11:22:33,2008/12/25,11:22:33\n'
      ',,,,,,,,,\n',
  )
  gdal.FileFromMemBuffer(
      f'{prefix}testcsvt.csvt',
      'Integer(5),Real(10.7),String(15),Integer,Real,String,'
      'DateTime,Date,Time\n',
  )


def _copy_features(src_layer: ogr.Layer, dst_layer: ogr.Layer) -> None:
  for feat in src_layer:
    dst_feat = ogr.Feature(feature_def=dst_layer.GetLayerDefn())
    dst_feat.SetFrom(feat)
    dst_layer.CreateFeature(dst_feat)

def _create_mixed_type_source() -> gdal.Dataset:
  src_ds = gdal.GetDriverByName('MEM').Create('', 0, 0, 0, gdal.GDT_Unknown)
  layer = src_ds.CreateLayer('layer')
  layer.CreateField(ogr.FieldDefn('foo'))
  layer.CreateField(ogr.FieldDefn('bar'))
  layer.CreateField(ogr.FieldDefn('baz'))
  layer.CreateField(ogr.FieldDefn('intfield', ogr.OFTInteger))
  layer.CreateField(ogr.FieldDefn('int64field', ogr.OFTInteger64))
  layer.CreateField(ogr.FieldDefn('realfield', ogr.OFTReal))
  feat = ogr.Feature(layer.GetLayerDefn())
  feat['foo'] = '00123'
  feat['bar'] = 'x'
  feat['baz'] = '1.25'
  feat['intfield'] = 1
  feat['int64field'] = 1_234_567_890_123
  feat['realfield'] = 1.25
  layer.CreateFeature(feat)
  return src_ds


def _create_coord_precision_ds(
    filename: str, geom_option: str
) -> tuple[gdal.Dataset, ogr.Layer]:
  ds = gdal.GetDriverByName('CSV').Create(filename, 0, 0, 0, gdal.GDT_Unknown)
  geom_fld = ogr.GeomFieldDefn('geometry', ogr.wkbUnknown)
  prec = ogr.CreateGeomCoordinatePrecision()
  prec.Set(1e-5, 1e-3, 1e-2)
  geom_fld.SetCoordinatePrecision(prec)
  layer = ds.CreateLayerFromGeomFieldDefn(
      'test', geom_fld, [f'GEOMETRY={geom_option}']
  )
  return ds, layer


@contextlib.contextmanager
def _csvwrk_context(
    subdir: str,
) -> Iterator[tuple[ogr.DataSource, str]]:  # pyrefly: ignore[missing-attribute]
  with gcore_util.VsimemCleanupDir(f'/vsimem/{subdir}/') as csvwrk:
    filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
    with ogr.Open(filepath) as src_ds:
      csv_tmpds = ogr.GetDriverByName('CSV').CreateDataSource(csvwrk)
      new_layer = csv_tmpds.CreateLayer('pm1')
      new_layer.CreateField(ogr.FieldDefn(_PM_CODE_FIELD, ogr.OFTInteger))
      new_layer.CreateField(ogr.FieldDefn(_INFO_SOURCE_FIELD, ogr.OFTString))
      src_layer = src_ds.GetLayerByName('prime_meridian')
      _copy_features(src_layer, new_layer)
    yield csv_tmpds, csvwrk


class OgrCsvTest(ogr_util.DriverTestCase, parameterized.TestCase):

  def setUp(self) -> None:  # pyrefly: ignore[bad-override]
    super().setUp(ogr_util.CSV_DRIVER, EXT)

  def test_csv_00_basic_driver_tests(self):
    filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer_by_index = src.GetLayerByIndex(0)
    layer_by_name = src.GetLayerByName('prime_meridian')
    self.assertEqual(layer_by_index.GetName(), 'prime_meridian')
    self.assertEqual(layer_by_name.GetName(), 'prime_meridian')

  def test_csv_02_check_layer(self):
    filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
    self.CheckOpen(filepath)
    layer = self.src.GetLayerByName('prime_meridian')
    self.assertTrue(layer)

    # Check definition.
    layer_defn = layer.GetLayerDefn()
    self.assertEqual(layer_defn.GetName(), 'prime_meridian')
    num_fields = layer_defn.GetFieldCount()
    self.assertEqual(num_fields, 10)

    field_names = [
        layer_defn.GetFieldDefn(i).GetName() for i in range(num_fields)
    ]
    expected_names = [
        'PRIME_MERIDIAN_CODE',
        'PRIME_MERIDIAN_NAME',
        'GREENWICH_LONGITUDE',
        'UOM_CODE',
        'REMARKS',
        'INFORMATION_SOURCE',
        'DATA_SOURCE',
        'REVISION_DATE',
        'CHANGE_ID',
        'DEPRECATED',
    ]
    self.assertCountEqual(field_names, expected_names)

    field_index = layer.GetLayerDefn().GetFieldIndex('PRIME_MERIDIAN_CODE')
    values = [feat.GetField(field_index) for feat in layer]
    expected = ['8901', '8902', '8903', '8904']
    self.assertEqual(values, expected)

  def test_csv_21_quoted_headers(self):
    """Test that headers in double quotes are read correctly."""
    filename = ogr_util.GetTestFilePath('testquoteheader1.csv')
    with self.CheckOpen(filename) as csv_ds:
      layer = csv_ds.GetLayerByName('testquoteheader1')
      self.assertIsNotNone(layer)
      layer.ResetReading()

      expect = ['test', '2000', '2000.12']
      result = [
          layer.GetLayerDefn().GetFieldDefn(i).GetNameRef() for i in range(3)
      ]
      self.assertEqual(result, expect)

    filename = ogr_util.GetTestFilePath('testquoteheader2.csv')
    with ogr.Open(filename) as csv_ds:
      self.assertIsNotNone(csv_ds)

      layer = csv_ds.GetLayerByName('testquoteheader2')
      self.assertIsNotNone(layer)
      layer.ResetReading()

      expect = ['field_1', 'field_2', 'field_3']
      result = [
          layer.GetLayerDefn().GetFieldDefn(i).GetNameRef() for i in range(3)
      ]
      self.assertEqual(result, expect)

  def test_single_column_csv(self):
    """Test that a csv file with a single column can be written and read from.

    This is largely copied from ogr_csv_24.
    """
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/single.csv', '/vsimem/invalid.csv']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      fh = gdal.VSIFOpenL('/vsimem/invalid.csv', 'wb')
      gdal.VSIFCloseL(fh)

      # A vsimem file should not prevent creating a new CSV file.
      # https://trac.osgeo.org/gdal/ticket/4824
      with self.driver.CreateDataSource('/vsimem/single.csv') as ds:
        layer = ds.CreateLayer('single')
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
        feat = ogr.Feature(layer.GetLayerDefn())
        layer.CreateFeature(feat)
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField(0, 'bar')
        layer.CreateFeature(feat)

      with self.CheckOpen('/vsimem/single.csv') as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(1, layer.GetLayerDefn().GetFieldCount())
        feat = layer.GetNextFeature()
        self.assertEqual('', feat.GetField(0))
        feat = layer.GetNextFeature()
        self.assertEqual('bar', feat.GetField(0))

  def test_backslash_quote_in_csv(self):
    """Make sure backslashes are not treated specially, in or out of quotes."""

    filename = ogr_util.GetTestFilePath('backslash_quote.csv')
    csv_ds = self.CheckOpen(filename)

    # Make sure column names are exactly as expected.
    layer = csv_ds.GetLayerByName('backslash_quote')
    self.assertIsNotNone(layer)
    layer.ResetReading()
    expect = ['Description', 'Attr0', 'Lon', 'Lat']
    num_attrs = layer.GetLayerDefn().GetFieldCount()
    result = [
        layer.GetLayerDefn().GetFieldDefn(attr_index).GetNameRef()
        for attr_index in range(num_attrs)
    ]
    self.assertEqual(result, expect)

    # Make sure table contents are exactly as expected.
    # pylint: disable=bad-whitespace
    expect = [
        ['three things', 'aaa', 'bbb', 'ccc'],
        ['three more things', 'ddd', 'e"e"e', 'f""f""f""'],
        ['backslashes outside quotes', '\\ggg', 'hhh\\', 'i\\ii'],
        ['double backslashes outside quotes', '\\\\jjj', 'kkk\\\\', 'l\\\\ll'],
        ['backslashes inside quotes', '\\mmm', 'nnn\\', 'o\\oo'],
        ['double backslashes inside quotes', '\\\\ppp', 'qqq\\\\', 'r\\\\rr'],
        ['yet another three things', 'sss', 'ttt', 'uuu'],
    ]
    results = []
    for feat in layer:
      result = [feat.GetField(attr_index) for attr_index in range(num_attrs)]
      results.append(result)
    self.assertEqual(results, expect)

  def test_csv_2(self):
    filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
    csv_ds = self.CheckOpen(filepath)

    with gdal.quiet_errors():
      self.assertIsNone(csv_ds.CreateLayer('foo'))
      self.assertNotEqual(csv_ds.DeleteLayer(0), 0)

    layer = csv_ds.GetLayerByName('prime_meridian')
    feat = ogr.Feature(layer.GetLayerDefn())
    with gdal.quiet_errors():
      self.assertNotEqual(layer.CreateField(ogr.FieldDefn('foo')), 0)
      self.assertNotEqual(layer.CreateFeature(feat), 0)

    field_index = layer.GetLayerDefn().GetFieldIndex(_PM_CODE_FIELD)
    values = [feature.GetField(field_index) for feature in layer]
    self.assertEqual(values, ['8901', '8902', '8903', '8904'])

  def test_csv_3(self):
    with _csvwrk_context('csvwrk_3') as (csv_tmpds, _):
      layer = csv_tmpds.GetLayer(0)
      field_index = layer.GetLayerDefn().GetFieldIndex(_PM_CODE_FIELD)
      values = [feat.GetField(field_index) for feat in layer]
      self.assertEqual(values, [8901, 8902, 8903, 8904])

  def test_csv_5(self):
    with _csvwrk_context('csvwrk_5') as (csv_tmpds, csvwrk):
      filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
      with ogr.Open(filepath) as csv_ds:
        new_layer = csv_tmpds.CreateLayer(
            'pm2', options=['LINEFORMAT=CRLF', 'CREATE_CSVT=YES']
        )
        new_layer.CreateField(ogr.FieldDefn(_PM_CODE_FIELD, ogr.OFTInteger))
        new_layer.CreateField(ogr.FieldDefn(_INFO_SOURCE_FIELD, ogr.OFTString))
        src_layer = csv_ds.GetLayerByName('prime_meridian')
        _copy_features(src_layer, new_layer)

      csv_tmpds = None  # Close the dataset to flush the buffer.
      with ogr.Open(csvwrk, update=1) as csv_tmpds:

        layer2 = csv_tmpds.GetLayerByName('pm2')
        field_index = layer2.GetLayerDefn().GetFieldIndex(_PM_CODE_FIELD)
        vals = [feat.GetField(field_index) for feat in layer2]
        self.assertEqual(vals, [8901, 8902, 8903, 8904])

        pm1_layer = csv_tmpds.GetLayerByName('pm1')
        self.assertIsNotNone(pm1_layer)
        for idx in range(csv_tmpds.GetLayerCount()):
          if csv_tmpds.GetLayer(idx).GetName() == 'pm1':
            break
        else:
          self.fail('Layer "pm1" not found in csv_tmpds')
        self.assertEqual(csv_tmpds.DeleteLayer(idx), 0)
        self.assertEqual(csv_tmpds.GetLayerCount(), 1)
        self.assertEqual(csv_tmpds.GetLayer(0).GetName(), 'pm2')
        with gdal.quiet_errors():
          self.assertNotEqual(csv_tmpds.DeleteLayer(-1), 0)
          self.assertNotEqual(
              csv_tmpds.DeleteLayer(csv_tmpds.GetLayerCount()), 0
          )

  def test_csv_8(self):
    with _csvwrk_context('csvwrk_8') as (_, csvwrk):
      with ogr.Open(csvwrk, update=1) as ds:
        layer = ds.GetLayer(0)
        feat = ogr.Feature(feature_def=layer.GetLayerDefn())
        feat.SetField(_PM_CODE_FIELD, '7000')
        feat.SetField(_INFO_SOURCE_FIELD, 'This is a newline test\n')
        layer.CreateFeature(feat)

      with ogr.Open(csvwrk) as ds:
        layer = ds.GetLayer(0)
        layer.ResetReading()
        field_index = layer.GetLayerDefn().GetFieldIndex(_PM_CODE_FIELD)
        vals = [feat.GetField(field_index) for feat in layer]
        self.assertEqual(vals, ['8901', '8902', '8903', '8904', '7000'])

  def test_csv_10(self):
    filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
    with ogr.Open(filepath) as csv_ds:
      layer = csv_ds.GetLayerByName('prime_meridian')
      self.assertFalse(layer.TestCapability('SequentialWrite'))
      self.assertFalse(layer.TestCapability('RandomRead'))
      self.assertFalse(layer.TestCapability('FastGetExtent'))
      self.assertFalse(layer.TestCapability('FastFeatureCount'))
      self.assertTrue(
          ogr.GetDriverByName('CSV').TestCapability('DeleteDataSource')
      )
      self.assertTrue(
          ogr.GetDriverByName('CSV').TestCapability('CreateDataSource')
      )
      self.assertFalse(csv_ds.TestCapability('CreateLayer'))
      self.assertFalse(csv_ds.TestCapability('DeleteLayer'))
    with gcore_util.VsimemCleanupDir('/vsimem/csvwrk_10/') as csvwrk:
      csv_tmpds = ogr.GetDriverByName('CSV').CreateDataSource(csvwrk)
      csv_tmpds.CreateLayer('test')
      csv_tmpds = None
      with ogr.Open(csvwrk, update=1) as csv_tmpds:
        layer = csv_tmpds.GetLayer(0)
        self.assertTrue(layer.TestCapability('SequentialWrite'))
        self.assertTrue(csv_tmpds.TestCapability('CreateLayer'))
        self.assertTrue(csv_tmpds.TestCapability('DeleteLayer'))

  def test_csv_11(self):
    with contextlib.ExitStack() as stack:
      for path in [
          '/vsimem/test_csv_11/testcsvt.csv',
          '/vsimem/test_csv_11/testcsvt.csvt',
      ]:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      _create_testcsvt('test_csv_11')
      with gdal.OpenEx('/vsimem/test_csv_11/testcsvt.csv') as csv_ds:
        self.assertIsNotNone(csv_ds)
        layer = csv_ds.GetLayerByName('testcsvt')
        # ResetReading is needed to ensure iterator starts from the first
        # feature after the layer was opened.
        layer.ResetReading()
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('INTCOL'), 12)
        self.assertAlmostEqual(feat.GetField('REALCOL'), 5.7)
        self.assertEqual(feat.GetField('STRINGCOL'), 'foo')
        self.assertEqual(
            feat.GetFieldAsString('DATETIME'), '2008/12/25 11:22:33'
        )
        self.assertEqual(feat.GetFieldAsString('DATE'), '2008/12/25')
        self.assertEqual(feat.GetFieldAsString('TIME'), '11:22:33')
        feat = layer.GetNextFeature()
        self.assertFalse(feat.IsFieldSet('INTCOL'))
        self.assertEqual(feat.GetFieldAsString('DATETIME'), '')
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(0).GetWidth(), 5)
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(1).GetWidth(), 10)
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(1).GetPrecision(), 7)
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(2).GetWidth(), 15)
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(6).GetType(), ogr.OFTDateTime
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(7).GetType(), ogr.OFTDate
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(8).GetType(), ogr.OFTTime
        )

  def test_csv_12(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/testcsvt.csv', '/vsimem/testcsvt.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      csvwrk = stack.enter_context(
          gcore_util.VsimemCleanupDir('/vsimem/csvwrk_12/')
      )
      _create_testcsvt()
      with ogr.Open('/vsimem/testcsvt.csv') as csv_ds:
        src_layer = csv_ds.GetLayerByName('testcsvt')
        csv_tmpds = ogr.GetDriverByName('CSV').CreateDataSource(csvwrk)
        options = ['CREATE_CSVT=YES']
        csv_lyr2 = csv_tmpds.CreateLayer('testcsvt_copy', options=options)
        for i in range(src_layer.GetLayerDefn().GetFieldCount()):
          field_defn = src_layer.GetLayerDefn().GetFieldDefn(i)
          with gdal.quiet_errors():
            csv_lyr2.CreateField(field_defn)
        _copy_features(src_layer, csv_lyr2)
        with gdal.quiet_errors():
          self.assertIsNone(csv_tmpds.CreateLayer('testcsvt_copy'))
        csv_tmpds = None
      with ogr.Open(f'{csvwrk}testcsvt_copy.csv') as csv_ds:
        self.assertIsNotNone(csv_ds)
        layer = csv_ds.GetLayerByName('testcsvt_copy')
        layer.ResetReading()
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('INTCOL'), 12)
        self.assertAlmostEqual(feat.GetField('REALCOL'), 5.7)
        self.assertEqual(feat.GetField('STRINGCOL'), 'foo')

  def test_csv_13(self):
    with gcore_util.VsimemCleanupDir('/vsimem/csvwrk_13/') as csvwrk:
      csv_tmpds = ogr.GetDriverByName('CSV').CreateDataSource(csvwrk)

      options = ['GEOMETRY=AS_WKT', 'CREATE_CSVT=YES']

      layer = csv_tmpds.CreateLayer('as_wkt', options=options)
      layer.CreateField(ogr.FieldDefn('ADATA', ogr.OFTString))
      self.assertEqual(layer.GetLayerDefn().GetFieldCount(), 1)
      dst_feat = ogr.Feature(feature_def=layer.GetLayerDefn())
      dst_feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 2)'))
      dst_feat.SetField('ADATA', 'avalue')
      layer.CreateFeature(dst_feat)

      layer = csv_tmpds.CreateLayer('as_wkt_no_field', options=options)
      dst_feat = ogr.Feature(feature_def=layer.GetLayerDefn())
      dst_feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 2)'))
      layer.CreateFeature(dst_feat)

      layer = csv_tmpds.CreateLayer(
          'as_xy', options=['GEOMETRY=AS_XY', 'CREATE_CSVT=YES']
      )
      layer.CreateField(ogr.FieldDefn('ADATA', ogr.OFTString))
      dst_feat = ogr.Feature(feature_def=layer.GetLayerDefn())
      dst_feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 2)'))
      dst_feat.SetField('ADATA', 'avalue')
      layer.CreateFeature(dst_feat)
      dst_feat = ogr.Feature(feature_def=layer.GetLayerDefn())
      dst_feat.SetGeometry(ogr.CreateGeometryFromWkt('LINESTRING(1 2,3 4)'))
      dst_feat.SetField('ADATA', 'avalue')
      layer.CreateFeature(dst_feat)

      layer = csv_tmpds.CreateLayer(
          'as_yx', options=['GEOMETRY=AS_YX', 'CREATE_CSVT=YES']
      )
      layer.CreateField(ogr.FieldDefn('ADATA', ogr.OFTString))
      dst_feat = ogr.Feature(feature_def=layer.GetLayerDefn())
      dst_feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 2)'))
      dst_feat.SetField('ADATA', 'avalue')
      layer.CreateFeature(dst_feat)

      layer = csv_tmpds.CreateLayer(
          'as_xyz', options=['GEOMETRY=AS_XYZ', 'CREATE_CSVT=YES']
      )
      layer.CreateField(ogr.FieldDefn('ADATA', ogr.OFTString))
      dst_feat = ogr.Feature(feature_def=layer.GetLayerDefn())
      dst_feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 2 3)'))
      dst_feat.SetField('ADATA', 'avalue')
      layer.CreateFeature(dst_feat)

      csv_tmpds = None
      with ogr.Open(csvwrk) as csv_tmpds:
        layer = csv_tmpds.GetLayerByName('as_wkt')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('WKT'), 'POINT (1 2)')
        layer.ResetReading()
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('ADATA'), 'avalue')

        layer = csv_tmpds.GetLayerByName('as_wkt_no_field')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('WKT'), 'POINT (1 2)')

        layer = csv_tmpds.GetLayerByName('as_xy')
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(0).GetName(), 'X')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('X'), 1)
        feat = layer.GetNextFeature()
        self.assertFalse(feat.IsFieldSet('X'))

        layer = csv_tmpds.GetLayerByName('as_yx')
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(0).GetName(), 'Y')

        layer = csv_tmpds.GetLayerByName('as_xyz')
        self.assertEqual(layer.GetLayerDefn().GetFieldDefn(0).GetName(), 'X')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('X'), 1)

  def test_csv_14(self):
    with gcore_util.VsimemCleanupDir('/vsimem/csvwrk_14/') as csvwrk:
      filepath = ogr_util.GetTestFilePath('prime_meridian.csv')
      with ogr.Open(filepath) as src_ds:
        csv_tmpds = ogr.GetDriverByName('CSV').CreateDataSource(csvwrk)
        new_layer = csv_tmpds.CreateLayer('pm1')
        new_layer.CreateField(ogr.FieldDefn(_PM_CODE_FIELD, ogr.OFTInteger))
        new_layer.CreateField(ogr.FieldDefn(_INFO_SOURCE_FIELD, ogr.OFTString))
        src_layer = src_ds.GetLayerByName('prime_meridian')
        _copy_features(src_layer, new_layer)
      csv_tmpds = None
      with ogr.Open(csvwrk, update=1) as csv_tmpds:
        with ogr.Open(filepath) as csv_ds:
          new_layer = csv_tmpds.CreateLayer(
              'pm3', options=['SEPARATOR=SEMICOLON']
          )
          new_layer.CreateField(ogr.FieldDefn(_PM_CODE_FIELD, ogr.OFTInteger))
          new_layer.CreateField(
              ogr.FieldDefn(_INFO_SOURCE_FIELD, ogr.OFTString)
          )
          src_layer = csv_ds.GetLayerByName('prime_meridian')
          _copy_features(src_layer, new_layer)
        field_index = new_layer.GetLayerDefn().GetFieldIndex(_PM_CODE_FIELD)
        vals = [feat.GetField(field_index) for feat in new_layer]
        self.assertEqual(vals, [8901, 8902, 8903, 8904])
      with ogr.Open(csvwrk) as ds:
        layer = ds.GetLayerByName('pm3')
        field_index = layer.GetLayerDefn().GetFieldIndex(_PM_CODE_FIELD)
        vals = [feat.GetField(field_index) for feat in layer]
        self.assertEqual(vals, ['8901', '8902', '8903', '8904'])

  def test_csv_17(self):
    csv_filepath = '/vsimem/wkt.csv'
    with gcore_util.GdalUnlinkWhenDone(csv_filepath):
      gdal.FileFromMemBuffer(
          csv_filepath,
          'WKT,id\n'
          '"POLYGON((6.25 1.25,7.25 1.25,7.25 2.25,6.25 2.25,6.25 1.25))",1\n'
          '"POINT(0.5 0.5)",2\n'
          '"POLYGON((1.001 1.001,3.999 3.999,3.2 1.6,1.001 1.001))",3\n',
      )
      with ogr.Open(csv_filepath) as csv_ds:
        csv_layer = csv_ds.GetLayer(0)
        self.assertEqual(csv_layer.GetLayerDefn().GetGeomType(), ogr.wkbUnknown)
        feat = csv_layer.GetNextFeature()
        self.assertEqual(
            feat.GetField('WKT'),
            'POLYGON((6.25 1.25,7.25 1.25,7.25 2.25,6.25 2.25,6.25 1.25))',
        )
        self.CheckFeatureGeometry(
            feat, 'POLYGON((6.25 1.25,7.25 1.25,7.25 2.25,6.25 2.25,6.25 1.25))'
        )
        feat = csv_layer.GetNextFeature()
        feat = csv_layer.GetNextFeature()
        self.CheckFeatureGeometry(
            feat, 'POLYGON((1.001 1.001,3.999 3.999,3.2 1.6,1.001 1.001))'
        )

  def test_csv_19(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/testnull.csv', '/vsimem/testnull.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      gdal.FileFromMemBuffer(
          '/vsimem/testnull.csv',
          'INTCOL,REALCOL,INTCOL2,REALCOL2,STRINGCOL\n12,5.7,abc,def,foo\n',
      )
      gdal.FileFromMemBuffer(
          '/vsimem/testnull.csvt', 'Integer,Real,Integer,Real,String\n'
      )
      with ogr.Open('/vsimem/testnull.csv') as csv_ds:
        self.assertIsNotNone(csv_ds)
        layer = csv_ds.GetLayerByName('testnull')
        layer.ResetReading()
        with gdal.quiet_errors():
          feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField('INTCOL'), 12)
        self.assertAlmostEqual(feat.GetField('REALCOL'), 5.7)
        self.assertEqual(feat.GetField('STRINGCOL'), 'foo')

  @parameterized.named_parameters(
      (
          'numeric_with_dash',
          'testnumheader1',
          '1 - 2,2-3\na,b\n',
          ['1 - 2', '2-3'],
      ),
      ('plain_numeric', 'testnumheader2', '1,2\na,b\n', ['field_1', 'field_2']),
  )
  def test_csv_20(
      self, basename: str, content: str, expected_fields: Sequence[str]
  ):
    filepath = f'/vsimem/{basename}.csv'
    with gcore_util.GdalUnlinkWhenDone(filepath):
      gdal.FileFromMemBuffer(filepath, content)
      with ogr.Open(filepath) as csv_ds:
        self.assertIsNotNone(csv_ds)
        layer = csv_ds.GetLayerByName(basename)
        self.assertIsNotNone(layer)
        for i, name in enumerate(expected_fields):
          self.assertEqual(
              layer.GetLayerDefn().GetFieldDefn(i).GetNameRef(), name
          )

  def test_csv_22(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/csv_with_utf8_bom.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/csv_with_utf8_bom.csv', b'\xef\xbb\xbfid,val\n1,foo\n'
      )
      with ogr.Open('/vsimem/csv_with_utf8_bom.csv') as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(0).GetNameRef(), 'id'
        )

  def test_csv_23(self):
    with gcore_util.VsimemCleanupDir('/vsimem/csvwrk_23/') as csvwrk:
      with ogr.GetDriverByName('CSV').CreateDataSource(csvwrk) as ds:
        layer = ds.CreateLayer(
            'utf8', options=['WRITE_BOM=YES', 'GEOMETRY=AS_WKT']
        )
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTInteger))
        layer.CreateField(ogr.FieldDefn('bar', ogr.OFTString))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('foo', 123)
        feat.SetField('bar', 'baz')
        geom = ogr.CreateGeometryFromWkt('POINT(0 1)')
        feat.SetGeometry(geom)
        layer.CreateFeature(feat)
      data = gcore_util.vsi_read_file_as_bytes(
          f'{csvwrk}utf8.csv', max_size=10000
      )
      # b'\xef\xbb\xbf' is the UTF-8 byte order mark (BOM).
      self.assertStartsWith(data, b'\xef\xbb\xbfWKT')

  def test_csv_24(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/single24.csv', '/vsimem/invalid.csv']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      fh = gdal.VSIFOpenL('/vsimem/invalid.csv', 'wb')
      gdal.VSIFCloseL(fh)
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/single24.csv'
      ) as ds:
        layer = ds.CreateLayer('single24')
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
        feat = ogr.Feature(layer.GetLayerDefn())
        layer.CreateFeature(feat)
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField(0, 'bar')
        layer.CreateFeature(feat)
      with ogr.Open('/vsimem/single24.csv') as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(layer.GetLayerDefn().GetFieldCount(), 1)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField(0), '')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField(0), 'bar')

  def test_csv_25(self):
    with gcore_util.VsimemCleanupDir('/vsimem/csvwrk_25/') as csvwrk:
      with ogr.GetDriverByName('CSV').CreateDataSource(csvwrk) as ds:
        layer = ds.CreateLayer('newlines', options=['LINEFORMAT=LF'])
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField(
            'foo', 'windows newline:\r\nlinux newline:\nend of string:'
        )
        layer.CreateFeature(feat)
      expected = 'foo\n"windows newline:\r\nlinux newline:\nend of string:"\n'
      data = gcore_util.vsi_read_file_as_string(
          f'{csvwrk}newlines.csv', max_size=10000
      )
      self.assertEqual(data, expected)

  def test_csv_26(self):
    with gcore_util.VsimemCleanupDir('/vsimem/csvwrk_26/') as csvwrk:
      with ogr.GetDriverByName('CSV').CreateDataSource(csvwrk) as ds:
        layer = ds.CreateLayer('num_padding', options=['LINEFORMAT=LF'])
        field = ogr.FieldDefn('foo', ogr.OFTReal)
        field.SetWidth(50)
        field.SetPrecision(25)
        layer.CreateField(field)
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('foo', 10.5)
        layer.CreateFeature(feat)
      expected = 'foo\n10.5000000000000000000000000\n'
      data = gcore_util.vsi_read_file_as_string(
          f'{csvwrk}num_padding.csv', max_size=10000
      )
      self.assertEqual(data, expected)

  def test_csv_27(self):
    filepath = ogr_util.GetTestFilePath('csv/test_eurostat.tsv')
    with ogr.Open(filepath) as ds:
      layer = ds.GetLayer(0)
      layer_defn = layer.GetLayerDefn()
      self.assertEqual(layer_defn.GetFieldCount(), 8)
      expected_fields = [
          ('unit', ogr.OFTString),
          ('geo', ogr.OFTString),
          ('time_2010', ogr.OFTReal),
          ('time_2010_flag', ogr.OFTString),
          ('time_2011', ogr.OFTReal),
          ('time_2011_flag', ogr.OFTString),
          ('time_2012', ogr.OFTReal),
          ('time_2012_flag', ogr.OFTString),
      ]
      for i, (name, ftype) in enumerate(expected_fields):
        with self.subTest(field=name):
          self.assertEqual(layer_defn.GetFieldDefn(i).GetName(), name)
          self.assertEqual(layer_defn.GetFieldDefn(i).GetType(), ftype)
      feat = layer.GetNextFeature()
      self.assertEqual(feat.GetField('unit'), 'NBR')
      self.assertEqual(feat.GetField('geo'), 'FOO')
      self.assertFalse(feat.IsFieldSet('time_2010'))
      self.assertFalse(feat.IsFieldSet('time_2010_flag'))
      self.assertEqual(feat.GetField('time_2011'), 1)
      self.assertEqual(feat.GetField('time_2011_flag'), 'u')
      self.assertAlmostEqual(feat.GetField('time_2012'), 2.34)
      self.assertFalse(feat.IsFieldSet('time_2012_flag'))

  def test_csv_28(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_28.csv'):
      gdal.FileFromMemBuffer('/vsimem/ogr_csv_28.csv', '1,2\n')
      with ogr.Open('/vsimem/ogr_csv_28.csv', update=1):
        pass
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/ogr_csv_28.csv', max_size=10000
      )
      self.assertEqual(data, '1,2\n')

  def test_csv_29(self):
    with gcore_util.VsimemCleanupDir('/vsimem/ogr_csv_29/') as csvwrk:
      with ogr.GetDriverByName('CSV').CreateDataSource(
          csvwrk, options=['GEOMETRY=AS_WKT']
      ) as ds:
        self.assertEqual(ds.TestCapability(ogr.ODsCCurveGeometries), 1)
        layer = ds.CreateLayer('test', geom_type=ogr.wkbNone)
        self.assertEqual(
            layer.CreateGeomField(
                ogr.GeomFieldDefn('geom__WKT_lyr1_EPSG_4326', ogr.wkbPoint)
            ),
            0,
        )
        self.assertEqual(
            layer.CreateGeomField(
                ogr.GeomFieldDefn('geom__WKT_lyr2_EPSG_32632', ogr.wkbPolygon)
            ),
            0,
        )
        with gdal.quiet_errors():
          self.assertNotEqual(
              layer.CreateGeomField(
                  ogr.GeomFieldDefn('geom__WKT_lyr2_EPSG_32632', ogr.wkbPolygon)
              ),
              0,
          )
      with ogr.Open(csvwrk, update=1) as ds:
        layer = ds.GetLayerByName('test')
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetGeomField(0, ogr.CreateGeometryFromWkt('POINT (1 2)'))
        feat.SetGeomField(
            1, ogr.CreateGeometryFromWkt('POLYGON ((0 0,0 1,1 1,1 0,0 0))')
        )
        layer.CreateFeature(feat)
      with ogr.Open(csvwrk) as ds:
        layer = ds.GetLayerByName('test')
        self.assertEqual(layer.GetLayerDefn().GetGeomFieldCount(), 2)
        srs = layer.GetLayerDefn().GetGeomFieldDefn(0).GetSpatialRef()
        self.assertEqual(srs.GetAuthorityCode(None), '4326')
        srs = layer.GetLayerDefn().GetGeomFieldDefn(1).GetSpatialRef()
        self.assertEqual(srs.GetAuthorityCode(None), '32632')
        feat = layer.GetNextFeature()
        geom = feat.GetGeomFieldRef('geom__WKT_lyr1_EPSG_4326')
        self.assertEqual(geom.ExportToWkt(), 'POINT (1 2)')
        geom = feat.GetGeomFieldRef('geom__WKT_lyr2_EPSG_32632')
        self.assertEqual(geom.ExportToWkt(), 'POLYGON ((0 0,0 1,1 1,1 0,0 0))')

  def test_csv_31(self):
    filepath = ogr_util.GetTestFilePath('csv/allCountries.txt')
    with ogr.Open(filepath) as ds:
      layer = ds.GetLayer(0)
      feat = layer.GetNextFeature()
      self.assertEqual(feat.GetField('GEONAMEID'), '3038814')
      self.assertAlmostEqual(feat.GetField('LATITUDE'), 42.5)
      self.assertEqual(
          feat.GetGeometryRef().ExportToWkt(), 'POINT (1.48333 42.5)'
      )
      layer.ResetReading()
      feat = layer.GetNextFeature()
      self.assertEqual(feat.GetField('GEONAMEID'), '3038814')
      self.assertEqual(layer.GetFeatureCount(), 10)

  def test_csv_32_bis(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/testtypeautodetect.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/testtypeautodetect.csv', 'foo,bar\n1.2,\n1234567890123,\n'
      )
      with gdal.OpenEx(
          '/vsimem/testtypeautodetect.csv',
          gdal.OF_VECTOR,
          open_options=['AUTODETECT_TYPE=YES'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertAlmostEqual(feat.GetField(0), 1.2)

  def test_autodetect_type_only_strings(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/only_strings.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/only_strings.csv', 'str1,str2,str3\nabcd,foo,test\n'
      )
      with gdal.OpenEx(
          '/vsimem/only_strings.csv',
          gdal.OF_VECTOR,
          open_options=['AUTODETECT_TYPE=YES'],
      ) as ds:
        layer = ds.GetLayer(0)
        for i in range(layer.GetLayerDefn().GetFieldCount()):
          with self.subTest(field_index=i):
            self.assertEqual(
                layer.GetLayerDefn().GetFieldDefn(i).GetType(), ogr.OFTString
            )
      with gdal.OpenEx(
          '/vsimem/only_strings.csv',
          gdal.OF_VECTOR,
          open_options=['AUTODETECT_TYPE=YES', 'AUTODETECT_WIDTH=YES'],
      ) as ds:
        layer = ds.GetLayer(0)
        col_width = [4, 3, 4]
        for i in range(layer.GetLayerDefn().GetFieldCount()):
          with self.subTest(field_index=i):
            self.assertEqual(
                layer.GetLayerDefn().GetFieldDefn(i).GetType(), ogr.OFTString
            )
            self.assertEqual(
                layer.GetLayerDefn().GetFieldDefn(i).GetWidth(), col_width[i]
            )

  def test_csv_33(self):
    filepath = ogr_util.GetTestFilePath('csv/testtypeautodetectboolean.csv')
    with gdal.OpenEx(
        filepath,
        gdal.OF_VECTOR,
        open_options=['AUTODETECT_TYPE=YES'],
    ) as ds:
      layer = ds.GetLayer(0)
      feat = layer.GetNextFeature()
      col_values = [1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 'y']
      for i in range(layer.GetLayerDefn().GetFieldCount()):
        if i < 10:
          self.assertEqual(
              layer.GetLayerDefn().GetFieldDefn(i).GetSubType(), ogr.OFSTBoolean
          )
        else:
          self.assertNotEqual(
              layer.GetLayerDefn().GetFieldDefn(i).GetSubType(), ogr.OFSTBoolean
          )
        self.assertEqual(feat.GetField(i), col_values[i])
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/subtypes.csv', '/vsimem/subtypes.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/subtypes.csv'
      ) as ds:
        layer = ds.CreateLayer('test', options=['CREATE_CSVT=YES'])
        fld = ogr.FieldDefn('b', ogr.OFTInteger)
        fld.SetSubType(ogr.OFSTBoolean)
        layer.CreateField(fld)
        fld = ogr.FieldDefn('int16', ogr.OFTInteger)
        fld.SetSubType(ogr.OFSTInt16)
        layer.CreateField(fld)
        fld = ogr.FieldDefn('float32', ogr.OFTReal)
        fld.SetSubType(ogr.OFSTFloat32)
        layer.CreateField(fld)
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField(0, 1)
        feat.SetField(1, -32768)
        feat.SetField(2, 1.23)
        layer.CreateFeature(feat)
      with ogr.Open('/vsimem/subtypes.csv') as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTInteger
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(0).GetSubType(), ogr.OFSTBoolean
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(1).GetType(), ogr.OFTInteger
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(1).GetSubType(), ogr.OFSTInt16
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(2).GetType(), ogr.OFTReal
        )
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(2).GetSubType(), ogr.OFSTFloat32
        )
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField(0), 1)
        self.assertEqual(feat.GetField(1), -32768)
        self.assertAlmostEqual(feat.GetField(2), 1.23)

  def test_csv_34(self):
    with contextlib.ExitStack() as stack:
      for path in [
          '/vsimem/testtypeautodetectinteger64.csv',
          '/vsimem/int64.csv',
          '/vsimem/int64.csvt',
      ]:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      gdal.FileFromMemBuffer(
          '/vsimem/testtypeautodetectinteger64.csv',
          'int1,int64_1,int64_2,real1\n'
          '1,10000000000,10000000000,10000000000.0\n'
          '10000000000,1,10000000000,1.0\n',
      )
      with gdal.OpenEx(
          '/vsimem/testtypeautodetectinteger64.csv',
          gdal.OF_VECTOR,
          open_options=['AUTODETECT_TYPE=YES'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField(0), 1)
        self.assertEqual(feat.GetField(1), 10_000_000_000)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField(0), 10_000_000_000)
        self.assertEqual(feat.GetField(1), 1)
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/int64.csv'
      ) as ds:
        layer = ds.CreateLayer('test', options=['CREATE_CSVT=YES'])
        fld = ogr.FieldDefn('int64', ogr.OFTInteger64)
        layer.CreateField(fld)
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField(0, 10_000_000_000)
        layer.CreateFeature(feat)
      with ogr.Open('/vsimem/int64.csv') as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetField(0), 10_000_000_000)

  def test_csv_35(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_35.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_35.csv',
          'FIELD_1  "FIELD 2" FIELD_3\nVAL1   "VAL 2"   "VAL 3"\n',
      )
      with gdal.OpenEx(
          '/vsimem/ogr_csv_35.csv',
          gdal.OF_VECTOR,
          open_options=['MERGE_SEPARATOR=YES'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['FIELD_1'], 'VAL1')
        self.assertEqual(feat['FIELD 2'], 'VAL 2')
        self.assertEqual(feat['FIELD_3'], 'VAL 3')

  def test_csv_35_bis(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_35bis.csv'):
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_35bis.csv'
      ) as ds:
        layer = ds.CreateLayer('ogr_csv_35bis', options=['SEPARATOR=SPACE'])
        layer.CreateField(ogr.FieldDefn('FIELD_1', ogr.OFTString))
        layer.CreateField(ogr.FieldDefn('FIELD 2', ogr.OFTString))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('FIELD_1', 'VAL1')
        feat.SetField('FIELD 2', 'VAL 2')
        layer.CreateFeature(feat)
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/ogr_csv_35bis.csv', max_size=10000
      )
      self.assertIn('FIELD_1 "FIELD 2"', data)
      self.assertIn('VAL1 "VAL 2"', data)

  def test_csv_36(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_36.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_36.csv',
          'id,mygeometry,format\n'
          '1,"POINT(1 2)",wkt\n'
          '2,"{""type"": ""Point"", ""coordinates"" : [2, 49]}",geojson\n'
          '3,010100000000000000000008400000000000004940,wkb\n'
          '4,0101000020e610000000000000000008400000000000004940,ewkb\n'
          '5,something else,something else\n',
      )
      with gdal.OpenEx(
          '/vsimem/ogr_csv_36.csv',
          gdal.OF_VECTOR,
          open_options=['GEOM_POSSIBLE_NAMES=mygeometry,another_field'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 2)')
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['mygeometry'], 'POINT(1 2)')
        self.assertEqual(feat['format'], 'wkt')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (3 50)')
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (3 50)')
        feat = layer.GetNextFeature()
        self.assertIsNone(feat.GetGeometryRef())
      with gdal.OpenEx(
          '/vsimem/ogr_csv_36.csv',
          gdal.OF_VECTOR,
          open_options=['GEOM_POSSIBLE_NAMES=mygeom*'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 2)')
      with gdal.OpenEx(
          '/vsimem/ogr_csv_36.csv',
          gdal.OF_VECTOR,
          open_options=['GEOM_POSSIBLE_NAMES=*geometry'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 2)')
      with gdal.OpenEx(
          '/vsimem/ogr_csv_36.csv',
          gdal.OF_VECTOR,
          open_options=['GEOM_POSSIBLE_NAMES=*geom*'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 2)')
      with gdal.OpenEx(
          '/vsimem/ogr_csv_36.csv',
          gdal.OF_VECTOR,
          open_options=['GEOM_POSSIBLE_NAMES=bla'],
      ) as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(layer.GetLayerDefn().GetGeomFieldCount(), 0)
      with gdal.OpenEx(
          '/vsimem/ogr_csv_36.csv',
          gdal.OF_VECTOR,
          open_options=[
              'GEOM_POSSIBLE_NAMES=mygeometry',
              'KEEP_GEOM_COLUMNS=NO',
          ],
      ) as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(layer.GetLayerDefn().GetFieldCount(), 2)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 2)')
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['format'], 'wkt')

  def test_csv_37(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_37.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_37.csv',
          'id,y,other,x,z\n'
          '1,49,a,2,"100,5"\n'
          '2,"50,5",b,"3,5",\n'
          '3,49,c,\n'
          '4,0,d,0,0\n',
      )
      with gdal.OpenEx(
          '/vsimem/ogr_csv_37.csv',
          gdal.OF_VECTOR,
          open_options=['X_POSSIBLE_NAMES=long,x', 'Y_POSSIBLE_NAMES=lat,y'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['x'], 2)
        self.assertEqual(feat['y'], 49)
        self.assertEqual(feat['other'], 'a')
        self.assertEqual(feat['z'], '100,5')
        feat = layer.GetNextFeature()
        self.assertEqual(
            feat.GetGeometryRef().ExportToWkt(), 'POINT (3.5 50.5)'
        )
        feat = layer.GetNextFeature()
        self.assertIsNone(feat.GetGeometryRef())
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (0 0)')
      with gdal.OpenEx(
          '/vsimem/ogr_csv_37.csv',
          gdal.OF_VECTOR,
          open_options=[
              'X_POSSIBLE_NAMES=long,x',
              'Y_POSSIBLE_NAMES=lat,y',
              'Z_POSSIBLE_NAMES=z',
          ],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(
            feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49 100.5)'
        )
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['x'], 2)
        self.assertEqual(feat['y'], 49)
        self.assertEqual(feat['other'], 'a')
        self.assertAlmostEqual(feat['z'], 100.5)
        feat = layer.GetNextFeature()
        self.assertEqual(
            feat.GetGeometryRef().ExportToWkt(), 'POINT (3.5 50.5)'
        )
        feat = layer.GetNextFeature()
        self.assertIsNone(feat.GetGeometryRef())
      with gdal.OpenEx(
          '/vsimem/ogr_csv_37.csv',
          gdal.OF_VECTOR,
          open_options=[
              'X_POSSIBLE_NAMES=long,x',
              'Y_POSSIBLE_NAMES=lat,y',
              'KEEP_GEOM_COLUMNS=NO',
          ],
      ) as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(layer.GetLayerDefn().GetFieldCount(), 3)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['other'], 'a')

  def test_csv_38(self):
    with contextlib.ExitStack() as stack:
      for path in [
          '/vsimem/ogr_csv_38.csv',
          '/vsimem/ogr_csv_38.csvt',
          '/vsimem/ogr_csv_38.prj',
      ]:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      srs = osr.SpatialReference()
      srs.SetFromUserInput('EPSG:4326')
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_38.csv'
      ) as ds:
        layer = ds.CreateLayer(
            'ogr_csv_38',
            srs=srs,
            options=[
                'GEOMETRY=AS_WKT',
                'CREATE_CSVT=YES',
                'GEOMETRY_NAME=mygeom',
            ],
        )
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 1)
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(2 49)'))
        layer.CreateFeature(feat)
      with ogr.Open('/vsimem/ogr_csv_38.csv') as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(
            layer.GetLayerDefn().GetGeomFieldDefn(0).GetName(), 'geom_mygeom'
        )
        self.assertGreaterEqual(
            layer.GetLayerDefn()
            .GetGeomFieldDefn(0)
            .GetSpatialRef()
            .ExportToWkt()
            .find('4326'),
            0,
        )
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')

  def test_csv_39(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/ogr_csv_39.csv', '/vsimem/ogr_csv_39.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_39.csv'
      ) as ds:
        layer = ds.CreateLayer(
            'ogr_csv_39', options=['GEOMETRY=AS_XY', 'CREATE_CSVT=YES']
        )
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 1)
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(2 49)'))
        layer.CreateFeature(feat)
      with ogr.Open('/vsimem/ogr_csv_39.csv') as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')

  def test_csv_40(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_40.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_40.csv',
          'latitude,longitude,the_geom,id\n'
          '49,2,0101000020E61000004486E281C5C257C068B89DDA998F4640,1\n',
      )
      with gdal.OpenEx(
          '/vsimem/ogr_csv_40.csv',
          gdal.OF_VECTOR,
          open_options=[
              'X_POSSIBLE_NAMES=longitude',
              'Y_POSSIBLE_NAMES=latitude',
              'GEOM_POSSIBLE_NAMES=the_geom',
              'KEEP_GEOM_COLUMNS=NO',
          ],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')
        self.assertEqual(feat['id'], '1')

  def test_csv_41(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_41.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_41.csv', 'id,the_geom,foo\n1,,bar\n'
      )
      with gdal.OpenEx(
          '/vsimem/ogr_csv_41.csv',
          gdal.OF_VECTOR,
          open_options=['GEOM_POSSIBLE_NAMES=the_geom', 'KEEP_GEOM_COLUMNS=NO'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertIsNone(feat.GetGeometryRef())
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['foo'], 'bar')

  def test_csv_42(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_42.csv'):
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_42.csv'
      ) as ds:
        layer = ds.CreateLayer('ogr_csv_42')
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTInteger))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 1)
        self.assertEqual(layer.CreateFeature(feat), 0)

  def test_csv_43(self):
    filename = '/vsimem/ogr_csv_43.csv'
    with contextlib.ExitStack() as stack:
      for path in [filename, '/vsimem/ogr_csv_43.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      with ogr.GetDriverByName('CSV').CreateDataSource(filename) as ds:
        layer = ds.CreateLayer(
            'ogr_csv_43', options=['GEOMETRY=AS_WKT', 'CREATE_CSVT=YES']
        )
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 1)
        feat.SetField('foo', 'bar')
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(2 49)'))
        self.assertEqual(layer.CreateFeature(feat), 0)
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 2)
        feat.SetField('foo', 'baz')
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(3 50)'))
        self.assertEqual(layer.CreateFeature(feat), 0)
        self.assertEqual(layer.GetFeatureCount(), 2)
      with ogr.Open(filename) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetFeature(1)
        self.assertEqual(feat['id'], 1)
        self.assertEqual(feat['foo'], 'bar')
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')
        feat = layer.GetFeature(2)
        self.assertEqual(feat['id'], 2)
        self.assertEqual(feat['foo'], 'baz')

  def test_csv_44(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_44.csv'):
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_44.csv'
      ) as ds:
        layer = ds.CreateLayer('ogr_csv_44', options=['GEOMETRY=AS_WKT'])
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 1)
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(2 49)'))
        self.assertEqual(layer.CreateFeature(feat), 0)
        feat = layer.GetFeature(1)
        self.assertEqual(feat['id'], 1)
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (2 49)')
        feat = ogr.Feature(layer.GetLayerDefn())
        feat.SetField('id', 2)
        self.assertEqual(layer.CreateFeature(feat), 0)
        feat = layer.GetFeature(2)
        self.assertEqual(feat['id'], 2)
        self.assertIsNone(feat.GetGeometryRef())

  def test_csv_45(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_45.csv'):
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_45.csv'
      ) as ds:
        layer = ds.CreateLayer('ogr_csv_45', options=['GEOMETRY=AS_WKT'])
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
      with ogr.Open('/vsimem/ogr_csv_45.csv', update=1) as ds:
        layer = ds.GetLayer(0)
        layer.CreateField(ogr.FieldDefn('foo', ogr.OFTInteger))
        with ogr.Open('/vsimem/ogr_csv_45.csv') as ds2:
          lyr2 = ds2.GetLayer(0)
          self.assertEqual(lyr2.GetLayerDefn().GetFieldCount(), 3)

  def test_csv_46(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_46.csv'):
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_46.csv'
      ) as ds:
        layer = ds.CreateLayer('ogr_csv_46')
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        layer.CreateField(ogr.FieldDefn('X', ogr.OFTReal))
        layer.CreateField(ogr.FieldDefn('Y', ogr.OFTReal))
        layer.CreateField(ogr.FieldDefn('Z', ogr.OFTReal))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat['id'] = 1
        feat['X'] = 1
        feat['Y'] = 2
        feat['Z'] = 3
        layer.CreateFeature(feat)
      with gdal.OpenEx(
          '/vsimem/ogr_csv_46.csv',
          gdal.OF_VECTOR | gdal.OF_UPDATE,
          open_options=['X_POSSIBLE_NAMES=X', 'Y_POSSIBLE_NAMES=Y'],
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT (10 20 30)'))
        layer.SetFeature(feat)
      with ogr.Open('/vsimem/ogr_csv_46.csv') as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(layer.GetLayerDefn().GetFieldCount(), 4)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['id'], '1')
        self.assertEqual(feat['X'], '10')
        self.assertEqual(feat['Y'], '20')
        self.assertEqual(feat['Z'], '3')

  def test_csv_47(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_47.csv'):
      with ogr.GetDriverByName('CSV').CreateDataSource(
          '/vsimem/ogr_csv_47.csv'
      ) as ds:
        self.assertEqual(ds.TestCapability(ogr.ODsCMeasuredGeometries), 1)
        layer = ds.CreateLayer('ogr_csv_47', options=['GEOMETRY=AS_WKT'])
        self.assertEqual(layer.TestCapability(ogr.OLCMeasuredGeometries), 1)
        layer.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        feat = ogr.Feature(layer.GetLayerDefn())
        feat['id'] = 1
        feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT ZM (1 2 3 4)'))
        layer.CreateFeature(feat)
      with ogr.Open('/vsimem/ogr_csv_47.csv') as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(
            feat.GetGeometryRef().ExportToIsoWkt(), 'POINT ZM (1 2 3 4)'
        )

  def test_csv_48(self):
    with contextlib.ExitStack() as stack:
      for path in [
          '/vsimem/ogr_csv_48.csv',
          '/vsimem/ogr_csv_48.csvt',
          '/vsimem/ogr_csv_48_out.csv',
          '/vsimem/ogr_csv_48_out.csvt',
      ]:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_48.csvt',
          'JsonStringList,JsonStringList,JsonIntegerList,'
          'JsonInteger64List,JsonRealList\n',
      )
      gdal.FileFromMemBuffer(
          '/vsimem/ogr_csv_48.csv',
          'stringlist,emptystringlist,intlist,int64list,reallist\n'
          '"[""a"",null]",[],"[1]","[1234567890123]","[0.125]"\n',
      )
      gdal.VectorTranslate(
          '/vsimem/ogr_csv_48_out.csv',
          '/vsimem/ogr_csv_48.csv',
          format='CSV',
          layerCreationOptions=['CREATE_CSVT=YES', 'LINEFORMAT=LF'],
      )
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/ogr_csv_48_out.csv', max_size=10000
      )
      self.assertIn(
          'stringlist,emptystringlist,intlist,int64list,reallist', data
      )
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/ogr_csv_48_out.csvt', max_size=10000
      )
      self.assertIn('JSonStringList', data)

  def test_csv_49(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ogr_csv_49.csv'):
      gdal.FileFromMemBuffer('/vsimem/ogr_csv_49.csv', 'id,str\n1,\n')
      with gdal.OpenEx(
          '/vsimem/ogr_csv_49.csv', open_options=['EMPTY_STRING_AS_NULL=YES']
      ) as ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertTrue(feat.IsFieldNull('str'))

  def test_more_than_100_geom_fields(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/more_than_100.csv'):
      header = ','.join(f'geom_{i}' for i in range(101))
      data = ','.join(['' for _ in range(101)])
      gdal.FileFromMemBuffer(
          '/vsimem/more_than_100.csv', header + '\n' + data + '\n'
      )
      with gdal.quiet_errors():
        with ogr.Open('/vsimem/more_than_100.csv') as ds:
          layer = ds.GetLayer(0)
          layer.GetNextFeature()

  def test_string_quoting_always(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/quoting_always.csv', '/vsimem/quoting_always.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      src_ds = gdal.GetDriverByName('MEM').Create('', 0, 0, 0, gdal.GDT_Unknown)
      layer = src_ds.CreateLayer('layer')
      layer.CreateField(ogr.FieldDefn('AREA', ogr.OFTReal))
      layer.CreateField(ogr.FieldDefn('EAS_ID', ogr.OFTInteger))
      layer.CreateField(ogr.FieldDefn('PRFEDEA', ogr.OFTString))
      feat = ogr.Feature(layer.GetLayerDefn())
      feat['AREA'] = 215229.266
      feat['EAS_ID'] = 168
      feat['PRFEDEA'] = '35043411'
      layer.CreateFeature(feat)
      gdal.VectorTranslate(
          '/vsimem/quoting_always.csv',
          src_ds,
          format='CSV',
          layerCreationOptions=[
              'CREATE_CSVT=YES',
              'STRING_QUOTING=ALWAYS',
              'LINEFORMAT=LF',
          ],
      )
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/quoting_always.csv', max_size=10000
      )
      self.assertIn('"AREA","EAS_ID","PRFEDEA"', data)
      self.assertIn('"35043411"', data)

  def test_string_quoting_if_ambiguous(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/quoting_ambiguous.csv'):
      src_ds = _create_mixed_type_source()
      gdal.VectorTranslate(
          '/vsimem/quoting_ambiguous.csv', src_ds, format='CSV'
      )
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/quoting_ambiguous.csv', max_size=10000
      )
      self.assertIn('"00123",x,"1.25",1,1234567890123,1.25', data)

  def test_string_quoting_if_needed(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/quoting_needed.csv'):
      src_ds = _create_mixed_type_source()
      gdal.VectorTranslate(
          '/vsimem/quoting_needed.csv',
          src_ds,
          format='CSV',
          layerCreationOptions=['STRING_QUOTING=IF_NEEDED'],
      )
      data = gcore_util.vsi_read_file_as_string(
          '/vsimem/quoting_needed.csv', max_size=10000
      )
      self.assertIn('00123,x,1.25,1,1234567890123,1.25', data)

  def test_iter_and_set_feature(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/iter_set.csv'):
      gdal.FileFromMemBuffer('/vsimem/iter_set.csv', 'id,str\n1,\n2,\n')
      ds = gdal.OpenEx('/vsimem/iter_set.csv', gdal.OF_UPDATE)
      layer = ds.GetLayer(0)
      count = 0
      for feat in layer:
        layer.SetFeature(feat)
        count += 1
      ds = None
      self.assertEqual(count, 2)

  def test_pipe_separated(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/test_pipe.psv'):
      gdal.FileFromMemBuffer('/vsimem/test_pipe.psv', 'id|str\n1|foo\n')
      ds = gdal.OpenEx('/vsimem/test_pipe.psv')
      layer = ds.GetLayer(0)
      feat = layer.GetNextFeature()
      self.assertEqual(feat['id'], '1')
      self.assertEqual(feat['str'], 'foo')
      ds = None

  def test_get_feature_count_and_attribute_filter(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/testcsvt.csv', '/vsimem/testcsvt.csvt']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      _create_testcsvt()
      ds = ogr.Open('/vsimem/testcsvt.csv')
      layer = ds.GetLayer(0)
      layer.SetAttributeFilter('INTCOL = -1')
      self.assertEqual(layer.GetFeatureCount(), 0)
      layer.SetAttributeFilter(None)
      self.assertEqual(layer.GetFeatureCount(), 2)
      ds = None

  def test_double_quotes_in_middle_of_field(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/dq_mid.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/dq_mid.csv',
          "id,coord,str\n1,50\xb046'06.6\"N 116\xb042'04.4,foo\n",
      )
      ds = ogr.Open('/vsimem/dq_mid.csv')
      layer = ds.GetLayer(0)
      feat = layer.GetNextFeature()
      self.assertEqual(feat['id'], '1')
      self.assertEqual(feat['str'], 'foo')
      ds = None

  def test_single_column(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/single_column.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/single_column.csv', 'WKT\n"POINT (1 2)"\n'
      )
      ds = ogr.Open('/vsimem/single_column.csv')
      layer = ds.GetLayer(0)
      feat = layer.GetNextFeature()
      self.assertEqual(feat['WKT'], 'POINT (1 2)')
      self.assertEqual(feat.GetGeometryRef().ExportToIsoWkt(), 'POINT (1 2)')
      ds = None

  @parameterized.named_parameters(
      ('comma', ','),
      ('semicolon', ';'),
      ('tab', '\t'),
      ('pipe', '|'),
  )
  def test_separator_single_occurence_no_space(self, sep: str):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/sep_test.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/sep_test.csv',
          'foo' + sep + 'bar' + sep + 'baz\n' + '1' + sep + '2' + sep + '3\n',
      )
      gdal.ErrorReset()
      with ogr.Open('/vsimem/sep_test.csv') as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['foo'], '1')
        self.assertEqual(feat['bar'], '2')
        self.assertEqual(feat['baz'], '3')

  @parameterized.named_parameters(
      ('comma', ','),
      ('semicolon', ';'),
  )
  def test_separator_single_occurence_space(self, sep: str):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/sep_space.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/sep_space.csv',
          'foo '
          + sep
          + ' bar '
          + sep
          + ' baz\n'
          + '1'
          + sep
          + '2'
          + sep
          + '3\n',
      )
      gdal.ErrorReset()
      with ogr.Open('/vsimem/sep_space.csv') as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['foo'], '1')
        self.assertEqual(feat['bar'], '2')
        self.assertEqual(feat['baz'], '3')

  @parameterized.named_parameters(
      ('comma', ',', ';'),
      ('semicolon', ';', ','),
      ('tab', '\t', ','),
      ('pipe', '|', ','),
  )
  def test_separator_with_other_sep_in_string(self, sep: str, other_sep: str):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/sep_other_str.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/sep_other_str.csv',
          'foo'
          + sep
          + '"bar'
          + other_sep
          + other_sep
          + other_sep
          + other_sep
          + 'rr"'
          + sep
          + 'baz\n'
          + '1'
          + sep
          + '2'
          + sep
          + '3\n',
      )
      gdal.ErrorReset()
      with ogr.Open('/vsimem/sep_other_str.csv') as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['foo'], '1')
        self.assertEqual(
            feat['bar' + other_sep + other_sep + other_sep + other_sep + 'rr'],
            '2',
        )
        self.assertEqual(feat['baz'], '3')

  @parameterized.named_parameters(
      ('comma', ',', ';'),
      ('semicolon', ';', ','),
      ('tab', '\t', ','),
      ('pipe', '|', ','),
  )
  def test_separator_with_other_sep(self, sep: str, other_sep: str):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/sep_other.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/sep_other.csv',
          'foo'
          + sep
          + 'bar'
          + other_sep
          + 'rr'
          + sep
          + 'baz\n'
          + '1'
          + sep
          + '2'
          + sep
          + '3\n',
      )
      with gdal.quiet_errors():
        ds = ogr.Open('/vsimem/sep_other.csv')
        self.assertIn('other candidate separator', gdal.GetLastErrorMsg())
      with ds:
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['foo'], '1')
        self.assertEqual(feat['bar' + other_sep + 'rr'], '2')
        self.assertEqual(feat['baz'], '3')

  @parameterized.named_parameters(
      ('comma', ',', 'COMMA', ';'),
      ('semicolon', ';', 'SEMICOLON', ','),
      ('tab', '\t', 'TAB', ','),
      ('pipe', '|', 'PIPE', ','),
      ('space', ' ', 'SPACE', ','),
  )
  def test_separator_open_option(self, sep: str, sep_opt: str, other_sep: str):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/sep_opt.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/sep_opt.csv',
          'foo'
          + sep
          + 'bar'
          + other_sep
          + other_sep
          + other_sep
          + other_sep
          + 'rr'
          + sep
          + 'baz\n'
          + '1'
          + sep
          + '2'
          + sep
          + '3\n',
      )
      gdal.ErrorReset()
      with gdal.OpenEx(
          '/vsimem/sep_opt.csv',
          gdal.OF_VECTOR,
          open_options=['SEPARATOR=' + sep_opt],
      ) as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        layer = ds.GetLayer(0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['foo'], '1')
        self.assertEqual(
            feat['bar' + other_sep + other_sep + other_sep + other_sep + 'rr'],
            '2',
        )
        self.assertEqual(feat['baz'], '3')

  def test_get_extent_3d(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/ext3d.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/ext3d.csv', 'id,WKT\n1,POINT Z(1 1 1)\n1,POINT Z(2 2 2)'
      )
      gdal.ErrorReset()
      ds = gdal.OpenEx(
          '/vsimem/ext3d.csv', gdal.OF_VECTOR, open_options=['SEPARATOR=COMMA']
      )
      self.assertEqual(gdal.GetLastErrorMsg(), '')
      layer = ds.GetLayer(0)
      ext2d = layer.GetExtent()
      self.assertEqual(ext2d, (1.0, 2.0, 1.0, 2.0))
      ext3d = layer.GetExtent3D()
      self.assertEqual(ext3d, (1.0, 2.0, 1.0, 2.0, 1.0, 2.0))
      ds = None

  def test_read_header_with_line_break(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/header_lb.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/header_lb.csv',
          '"Column one","Column two","Column with a\n'
          'line break","Column three","Another\n'
          'line break","Column four","Column five"\n'
          '1,2,3,4,5,6,7\n',
      )
      ds = ogr.Open('/vsimem/header_lb.csv')
      layer = ds.GetLayer(0)
      lyr_defn = layer.GetLayerDefn()
      names = [
          lyr_defn.GetFieldDefn(i).GetName()
          for i in range(lyr_defn.GetFieldCount())
      ]
      self.assertEqual(
          names,
          [
              'Column one',
              'Column two',
              'Column with a\nline break',
              'Column three',
              'Another\nline break',
              'Column four',
              'Column five',
          ],
      )
      feat = layer.GetNextFeature()
      vals = [feat.GetField(i) for i in range(lyr_defn.GetFieldCount())]
      self.assertEqual(vals, ['1', '2', '3', '4', '5', '6', '7'])
      ds = None

  def test_geom_coord_precision_as_wkt(self):
    filename = '/vsimem/coord_p_wkt.csv'
    with gcore_util.GdalUnlinkWhenDone(filename):
      ds, layer = _create_coord_precision_ds(filename, 'AS_WKT')
      geom_fld = layer.GetLayerDefn().GetGeomFieldDefn(0)
      prec = geom_fld.GetCoordinatePrecision()
      self.assertAlmostEqual(prec.GetXYResolution(), 1e-5)
      self.assertAlmostEqual(prec.GetZResolution(), 1e-3)
      feat = ogr.Feature(layer.GetLayerDefn())
      feat.SetGeometry(
          ogr.CreateGeometryFromWkt(
              'POINT(1.23456789 2.34567891 9.87654321 -1.23456789)'
          )
      )
      layer.CreateFeature(feat)
      ds.Close()
      data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
      self.assertIn(b'POINT ZM (1.23457 2.34568 9.877 -1.23)', data)

  def test_geom_coord_precision_as_xyz(self):
    filename = '/vsimem/coord_p_xyz.csv'
    with gcore_util.GdalUnlinkWhenDone(filename):
      ds, layer = _create_coord_precision_ds(filename, 'AS_XYZ')
      feat = ogr.Feature(layer.GetLayerDefn())
      feat.SetGeometry(
          ogr.CreateGeometryFromWkt(
              'POINT(1.23456789 2.34567891 9.87654321 -1.23456789)'
          )
      )
      layer.CreateFeature(feat)
      ds.Close()
      data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
      self.assertIn(b'1.23457,2.34568,9.877', data)

  def test_invalid_geometry_option(self):
    with contextlib.ExitStack() as stack:
      for path in ['/vsimem/inv_geom.csv', '/vsimem/inv_geom2.csv']:
        stack.enter_context(gcore_util.GdalUnlinkWhenDone(path))
      filename = '/vsimem/inv_geom.csv'
      ds = gdal.GetDriverByName('CSV').Create(
          filename, 0, 0, 0, gdal.GDT_Unknown
      )
      with gdal.quiet_errors():
        layer = ds.CreateLayer(
            'test', geom_type=ogr.wkbLineString25D, options=['GEOMETRY=AS_XYZ']
        )
      self.assertIsNone(layer)
      ds = None
      filename = '/vsimem/inv_geom2.csv'
      ds = gdal.GetDriverByName('CSV').Create(
          filename, 0, 0, 0, gdal.GDT_Unknown
      )
      with gdal.quiet_errors():
        layer = ds.CreateLayer(
            'test', geom_type=ogr.wkbLineString25D, options=['GEOMETRY=foo']
        )
      self.assertIsNone(layer)
      ds = None

  def test_force_opening(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/test_force.bin'):
      gdal.FileFromMemBuffer('/vsimem/test_force.bin', 'foo\nbar\n')
      with gdal.quiet_errors():
        ds = gdal.OpenEx('/vsimem/test_force.bin')
      self.assertIsNone(ds)
      with gdal.OpenEx('/vsimem/test_force.bin', allowed_drivers=['CSV']) as ds:
        self.assertEqual(ds.GetDriver().GetDescription(), 'CSV')

  def test_inf_nan(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/inf_nan.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/inf_nan.csv', 'id,v\n1,10.0\n2,inf\n3,-inf\n4,nan\n'
      )
      with gdal.OpenEx(
          '/vsimem/inf_nan.csv', open_options=['AUTODETECT_TYPE=YES']
      ) as ds:
        layer = ds.GetLayer(0)
        self.assertEqual(
            layer.GetLayerDefn().GetFieldDefn(1).GetType(), ogr.OFTReal
        )
        feat = layer.GetNextFeature()
        self.assertEqual(feat['v'], 10.0)
        feat = layer.GetNextFeature()
        self.assertEqual(feat['v'], float('inf'))
        feat = layer.GetNextFeature()
        self.assertEqual(feat['v'], float('-inf'))
        feat = layer.GetNextFeature()
        self.assertTrue(math.isnan(feat['v']))

  def test_invalid_wkt(self):
    with gcore_util.GdalUnlinkWhenDone('/vsimem/invalid_wkt.csv'):
      gdal.FileFromMemBuffer(
          '/vsimem/invalid_wkt.csv', 'id,WKT\n1,"POINT (1"\n1,"POINT (1 2)"\n'
      )
      with ogr.Open('/vsimem/invalid_wkt.csv') as ds:
        layer = ds.GetLayer(0)
        gdal.ErrorReset()
        with gdal.quiet_errors():
          feat = layer.GetNextFeature()
        self.assertIsNone(feat.GetGeometryRef())
        feat = layer.GetNextFeature()
        self.assertEqual(feat.GetGeometryRef().ExportToWkt(), 'POINT (1 2)')


if __name__ == '__main__':
  googletest.main()
