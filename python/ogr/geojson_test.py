# Copyright 2015 Google Inc. All Rights Reserved.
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
###############################################################################
# Copyright (c) 2007, Mateusz Loskot <mateusz@loskot.net>
# Copyright (c) 2009-2014, Even Rouault <even dot rouault at spatialys.com>
# Copyright (c) 2013, Kyle Shannon <kyle at pobox dot com>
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
###############################################################################

"""Test OGR handling of GeoJSON files.

This is a rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/ogr/ogr_geojson.py

Tests are numbered in comments to match the upstream autotest test where there
is a match.
"""

import json
import locale
import math
import pathlib
import re
import struct
from typing import Any

from osgeo import gdal
from osgeo import ogr
from osgeo import osr

from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

DRIVER = ogr_util.GEOJSON_DRIVER
EXT = '.geojson'

DEFAULT_LAYER_NAME = 'OGRGeoJSON'


def _create_field(
    layer: ogr.Layer, name: str, field_type: int = ogr.OFTString
) -> None:
  field_definition = ogr.FieldDefn(name, field_type)
  if layer.CreateField(field_definition) != ogr.OGRERR_NONE:
    raise RuntimeError(f'Failed to create field {name!r}')


class OgrGeoJsonTest(parameterized.TestCase, ogr_util.DriverTestCase):

  def setUp(self) -> None:  # pyrefly: ignore[bad-override]
    for mod in (gdal, ogr, osr):
      self.enter_context(mod.ExceptionMgr(useExceptions=True))
    super().setUp(DRIVER, EXT)

  def _verify_shape_copy_to_geojson(
      self,
      shape_name: str,
      fids: list[int],
      names: list[str],
      compress: str | None = None,
  ) -> None:
    """Copies a shapefile to GeoJSON (optionally compressed) and verifies it."""
    vsi_dir = self.enter_context(
        gcore_util.VsimemCleanupDir(f'/vsimem/{self._testMethodName}/')
    )
    if compress == '/vsigzip/':
      dst_name = f'/vsigzip/{vsi_dir}/{shape_name}.geojson.gz'
    else:
      dst_name = f'{vsi_dir}/{shape_name}.geojson'

    src_path = ogr_util.GetTestFilePath(f'{shape_name}.shp')
    with gdal.OpenEx(src_path, gdal.OF_VECTOR | gdal.OF_READONLY) as shp_ds:
      shp_lyr = shp_ds.GetLayer(0)
      orig_feats = list(ogr_util.Features(shp_lyr))

    with self.driver.Create(dst_name, 0, 0, 0, gdal.GDT_Unknown) as dst:
      self.assertIsNotNone(dst)
      lyr = dst.CreateLayer(shape_name)
      self.assertIsNotNone(lyr)
      self.assertEqual(lyr.GetDataset().GetDescription(), dst.GetDescription())
      _create_field(lyr, 'FID', ogr.OFTReal)
      _create_field(lyr, 'NAME', ogr.OFTString)

      dst_feat = ogr.Feature(feature_def=lyr.GetLayerDefn())
      for feat in orig_feats:
        dst_feat.SetFrom(feat)
        self.assertEqual(lyr.CreateFeature(dst_feat), ogr.OGRERR_NONE)

    with gdal.OpenEx(dst_name, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      self.assertIsNotNone(ds)
      lyr = ds.GetLayer(0)
      self.assertIsNotNone(lyr)
      self.CheckFeaturesAgainstList(lyr, 'FID', fids)
      lyr.ResetReading()
      self.CheckFeaturesAgainstList(lyr, 'NAME', names)
      lyr.ResetReading()
      for orig_feat in orig_feats:
        feat = lyr.GetNextFeature()
        self.assertIsNotNone(feat)
        self.CheckFeatureGeometry(
            feat, orig_feat.GetGeometryRef(), max_error=0.001
        )

  def _verify_point_read(self) -> None:
    filepath = ogr_util.GetTestFilePath('point.geojson')
    with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as src:
      self.assertIsNotNone(src)
      self.assertEqual(src.GetDriver().ShortName.lower(), DRIVER)
      self.assertEqual(src.GetLayerCount(), 1)
      layer = src.GetLayerByName('point')
      self.CheckLayer(
          layer, 'point', 1, ogr.wkbPoint, 0, (100.0, 100.0, 0.0, 0.0)
      )

  def test02Point(self) -> None:
    self._verify_point_read()

  def test03Line(self):
    filepath = ogr_util.GetTestFilePath('linestring.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('linestring')
    self.CheckLayer(
        layer, 'linestring', 1, ogr.wkbLineString, 0, (100.0, 101.0, 0.0, 1.0)
    )

  def test04Polygon(self):
    filepath = ogr_util.GetTestFilePath('polygon.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('polygon')
    self.CheckLayer(
        layer, 'polygon', 1, ogr.wkbPolygon, 0, (100.0, 101.0, 0.0, 1.0)
    )

  def test05GeometryCollection(self):
    filepath = ogr_util.GetTestFilePath('geometrycollection.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('geometrycollection')
    self.CheckLayer(
        layer,
        'geometrycollection',
        1,
        ogr.wkbGeometryCollection,
        0,
        (100.0, 102.0, 0.0, 1.0),
    )

  def test06MultiPoint(self):
    filepath = ogr_util.GetTestFilePath('multipoint.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('multipoint')
    self.CheckLayer(
        layer, 'multipoint', 1, ogr.wkbMultiPoint, 0, (100.0, 101.0, 0.0, 1.0)
    )

  def test07MultiLineString(self):
    filepath = ogr_util.GetTestFilePath('multilinestring.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('multilinestring')
    self.CheckLayer(
        layer,
        'multilinestring',
        1,
        ogr.wkbMultiLineString,
        0,
        (100.0, 103.0, 0.0, 3.0),
    )

  def test08MultiPolygon(self):
    filepath = ogr_util.GetTestFilePath('multipolygon.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('multipolygon')
    self.CheckLayer(
        layer,
        'multipolygon',
        1,
        ogr.wkbMultiPolygon,
        0,
        (100.0, 103.0, 0.0, 3.0),
    )

  @parameterized.named_parameters(
      dict(
          testcase_name='point',
          shape_name='gjpoint',
          fids=[1],
          names=['Point 1'],
      ),
      dict(
          testcase_name='line',
          shape_name='gjline',
          fids=[1],
          names=['Line 1'],
      ),
      dict(
          testcase_name='poly',
          shape_name='gjpoly',
          fids=[1],
          names=['Polygon 1'],
      ),
      dict(
          testcase_name='multipoint',
          shape_name='gjmultipoint',
          fids=[1],
          names=['MultiPoint 1'],
      ),
      dict(
          testcase_name='multiline',
          shape_name='gjmultiline',
          fids=[2],
          names=['MultiLine 1'],
      ),
      dict(
          testcase_name='multipoly',
          shape_name='gjmultipoly',
          fids=[2],
          names=['MultiPoly 1'],
      ),
  )
  def test09ShapeToGeoJson(
      self, shape_name: str, fids: list[int], names: list[str]
  ) -> None:
    self._verify_shape_copy_to_geojson(shape_name, fids, names)

  @parameterized.named_parameters(
      dict(
          testcase_name='point',
          shape_name='gjpoint',
          fids=[1],
          names=['Point 1'],
      ),
      dict(
          testcase_name='line',
          shape_name='gjline',
          fids=[1],
          names=['Line 1'],
      ),
      dict(
          testcase_name='poly',
          shape_name='gjpoly',
          fids=[1],
          names=['Polygon 1'],
      ),
      dict(
          testcase_name='multipoint',
          shape_name='gjmultipoint',
          fids=[1],
          names=['MultiPoint 1'],
      ),
      dict(
          testcase_name='multiline',
          shape_name='gjmultiline',
          fids=[2],
          names=['MultiLine 1'],
      ),
      dict(
          testcase_name='multipoly',
          shape_name='gjmultipoly',
          fids=[2],
          names=['MultiPoly 1'],
      ),
  )
  def test10ShapeToGzipGeoJson(
      self, shape_name: str, fids: list[int], names: list[str]
  ) -> None:
    self._verify_shape_copy_to_geojson(
        shape_name, fids, names, compress='/vsigzip/'
    )

  def test11SrsName(self):
    filepath = ogr_util.GetTestFilePath('srs_name.geojson')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayerByName('srs_name')
    self.CheckLayer(
        layer,
        'srs_name',
        1,
        ogr.wkbGeometryCollection,
        0,
        (100.0, 102.0, 0.0, 1.0),
    )

    srs = layer.GetSpatialRef()
    self.assertEqual(int(srs.GetAuthorityCode('GEOGCS')), 4269)
    self.assertEqual(int(srs.GetAuthorityCode('PROJCS')), 26915)

    # TODO(schwehr): Why 26915 versus 26916?
    feature = layer.GetNextFeature()
    geometry = feature.GetGeometryRef().GetGeometryRef(0)
    srs2 = geometry.GetSpatialReference()
    self.assertEqual(int(srs2.GetAuthorityCode('GEOGCS')), 4269)
    self.assertEqual(int(srs2.GetAuthorityCode('PROJCS')), 26916)

  # Test 12 was rewritten as apps/ogrinfo_test.py.

  def test13CopyToStdout(self) -> None:
    gdal.ErrorReset()
    layer_name = 'gjpoint'
    filepath = ogr_util.GetTestFilePath(layer_name + '.shp')
    with (
        self.driver.Create('/vsistdout/', 0, 0, 0, gdal.GDT_Unknown) as dst,
        gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as src,
    ):
      layer = dst.CreateLayer(layer_name)
      _create_field(layer, 'FID', ogr.OFTReal)
      _create_field(layer, 'NAME')

      dst_feature = ogr.Feature(feature_def=layer.GetLayerDefn())
      src_layer = src.GetLayer(0)
      for feature in ogr_util.Features(src_layer):
        dst_feature.SetFrom(feature)
        layer.CreateFeature(dst_feature)

    # Unable to capture stdout from GDAL's C++ code. There will be noise
    # on the console.

    self.assertEqual(gdal.GetLastErrorNo(), 0)

  # TODO(schwehr): Rework test 14 to know which features generate geometry.

  def test14DegenerateGeometries(self) -> None:
    # TODO(schwehr): Rename file to have semantic meaning.
    filepath = ogr_util.GetTestFilePath('ogr_geojson_14.geojson')
    # This is intentionally reading degenerate geometries and will not
    # pass CheckOpen.
    with (
        gcore_util.VsimemCleanupDir('/vsimem/geojson_14/') as tmpdir,
        gdal.quiet_errors(),
        gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as src,
    ):
      self.assertEqual(src.GetLayerCount(), 1)
      src_layer = src.GetLayer(0)
      # TODO(schwehr): Explain how there is one more geometry than GDAL 1.
      self.assertEqual(src_layer.GetFeatureCount(), 27)

      dst_filepath = f'{tmpdir}/out_14.geojson'
      with self.driver.Create(dst_filepath, 0, 0, 0, gdal.GDT_Unknown) as dst:
        dst_layer = dst.CreateLayer('lyr')
        for feature in ogr_util.Features(src_layer):
          geometry = feature.GetGeometryRef()
          dst_feature = ogr.Feature(feature_def=dst_layer.GetLayerDefn())
          dst_feature.SetGeometry(geometry)
          dst_layer.CreateFeature(dst_feature)

      # Do some minimalistic checking.
      with gdal.OpenEx(dst_filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as dst:
        self.assertEqual(dst.GetLayerCount(), 1)
        dst_layer = dst.GetLayer(0)
        # TODO(schwehr): Explain how there is one more geometry than with GDAL 1
        # (27 instead of 26).
        self.assertEqual(dst_layer.GetFeatureCount(), 27)

  def test15ExportToJson(self):
    feature_defn = ogr.FeatureDefn()
    feature_defn.AddFieldDefn(ogr.FieldDefn('stringfield'))
    field_defn = ogr.FieldDefn('boolfield', ogr.OFTInteger)
    field_defn.SetSubType(ogr.OFSTBoolean)
    feature_defn.AddFieldDefn(field_defn)

    feature = ogr.Feature(feature_defn)
    feature.SetField('stringfield', 'bar')
    feature.SetField('boolfield', True)
    feature.SetFID(0)

    geometry = ogr.CreateGeometryFromWkt('POINT(1 2)')
    feature.SetGeometry(geometry)

    expected = {
        'geometry': {'type': 'Point', 'coordinates': [1.0, 2.0]},
        'id': 0,
        'properties': {'boolfield': True, 'stringfield': 'bar'},
        'type': 'Feature',
    }

    result = json.loads(feature.ExportToJson())
    self.assertEqual(result, expected)
    self.assertEqual(feature.ExportToJson(as_object=True), expected)

  def test20WithoutExtension(self) -> None:
    filenames = (
        'point.geojson',
        'geometrycollection.geojson',
        'multilinestring.geojson',
        'srs_name.geojson',
        'esrilinestring.json',
        'esripolygon.json',
    )

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_20/') as tmpdir:
      for idx, filename in enumerate(filenames):
        with self.subTest(filename=filename):
          filepath = ogr_util.GetTestFilePath(filename)
          data = pathlib.Path(filepath).read_bytes()
          dst_filepath = f'{tmpdir}/{idx}_{filename}'
          gdal.FileFromMemBuffer(dst_filepath, data)
          with (
              gdal.quiet_errors(),
              gdal.OpenEx(
                  dst_filepath, gdal.OF_VECTOR | gdal.OF_READONLY
              ) as src,
          ):
            self.assertIsNotNone(src)
            self.assertEqual(src.GetLayerCount(), 1)

  def testGeoJSON21GeocouchSpatialList(self):
    src = ogr.Open(
        '{"type": "FeatureCollection", "features":['
        '  {"type": "Feature",'
        '   "geometry": {"type":"Point","coordinates":[1,2]},'
        '   "properties": {"_id":"aid", "_rev":"arev", "type":"Feature",'
        '   "properties": {"intvalue" : 2, "floatvalue" : 3.2, '
        '   "strvalue" : "foo"}}}]}'
    )
    self.assertIsNotNone(src)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt('POINT (1 2)')
    self.CheckFeatureGeometry(feature, geom)

    self.assertEqual(feature.GetFieldAsString('_id'), 'aid')
    self.assertEqual(feature.GetFieldAsString('_rev'), 'arev')
    self.assertEqual(feature.GetFieldAsInteger('intvalue'), 2)

  def test22SeveralFeatures(self):
    src = ogr.Open(
        '{"type": "FeatureCollection", "features":['
        '  {"type": "Feature",'
        '   "geometry": {"type":"Point","coordinates":[1,2]},'
        '   "properties": {"_id":"aid", "_rev":"arev", "type":"Feature",'
        '     "properties":{"intvalue" : 2, "floatvalue" : 3.2, '
        '                   "strvalue" : "foo"}}},'
        '  {"type": "Feature",'
        '   "geometry": {"type":"Point","coordinates":[3,4]},'
        '   "properties": {"_id":"aid2", "_rev":"arev2", "type":"Feature",'
        '     "properties":{"intvalue" : 3.5, "str2value" : "bar"}}}]}'
    )
    self.assertIsNotNone(src)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt('POINT (1 2)')
    self.CheckFeatureGeometry(feature, geom)
    self.assertEqual(feature.GetFieldAsString('_id'), 'aid')
    self.assertEqual(feature.GetFieldAsString('_rev'), 'arev')
    self.assertEqual(feature.GetFieldAsInteger('intvalue'), 2)

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt('POINT (3 4)')
    self.CheckFeatureGeometry(feature, geom)
    self.assertEqual(feature.GetFieldAsString('_id'), 'aid2')
    self.assertEqual(feature.GetFieldAsString('_rev'), 'arev2')
    self.assertEqual(feature.GetFieldAsInteger('intvalue'), 3)
    self.assertEqual(feature.GetFieldAsDouble('intvalue'), 3.5)

  def test23BBoxAndTestSrs(self) -> None:
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_23/') as tmpdir:
      filepath = f'{tmpdir}/geojson_23.json'
      srs = osr.SpatialReference()
      srs.ImportFromEPSG(4322)
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as dst:
        layer = dst.CreateLayer('foo', srs=srs, options=['WRITE_BBOX=YES'])

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 10)'))
        layer.CreateFeature(feature)

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetGeometry(ogr.CreateGeometryFromWkt('POINT(2 20)'))
        layer.CreateFeature(feature)

        self.assertEqual(layer.GetExtent(), (1.0, 2.0, 10.0, 20.0))
        self.assertEqual(layer.GetExtent(geom_field=0), (1.0, 2.0, 10.0, 20.0))
        with (
            gdal.ExceptionMgr(useExceptions=False),
            ogr.ExceptionMgr(useExceptions=False),
            gdal.quiet_errors(),
        ):
          self.assertIsNone(layer.GetExtent(geom_field=1, can_return_null=True))

      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as src:
        self.assertEqual(src.GetDriver().ShortName.lower(), DRIVER)
        layer = src.GetLayer(0)
        srs.SetAxisMappingStrategy(osr.OAMS_TRADITIONAL_GIS_ORDER)
        self.assertIsSame(layer.GetSpatialRef(), srs)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('"bbox": [ 1, 10, 2, 20 ]', data)
      self.assertIn('"bbox": [ 1.0, 10.0, 1.0, 10.0 ]', data)
      self.assertIn('"bbox": [ 2.0, 20.0, 2.0, 20.0 ]', data)

  def test24AlternateForms(self) -> None:
    content = (
        'loadGeoJSON({"layerFoo": { "type": "Feature",'
        '  "geometry": {'
        '    "type": "Point",'
        '    "coordinates": [2, 49]'
        '    },'
        '  "name": "bar"'
        '},'
        '"layerBar": { "type": "FeatureCollection", "features" : [  {'
        '  "type": "Feature",'
        '  "geometry": {'
        '    "type": "Point",'
        '    "coordinates": [2, 49]'
        '    },'
        '  "other_name": "baz"'
        '}]}})'
    )

    geom = ogr.CreateGeometryFromWkt('POINT (2 49)')

    with (
        gcore_util.VsimemCleanupDir('/vsimem/geojson_24/') as tmpdir,
        gdal.OpenEx(content, gdal.OF_VECTOR | gdal.OF_READONLY) as src1,
    ):
      self.assertIsNotNone(src1)
      filepath = f'{tmpdir}/ogr_geojson_24.js'
      gdal.FileFromMemBuffer(filepath, content)
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as src2:
        self.assertIsNotNone(src2)
        for src in src1, src2:
          layer = src.GetLayerByName('layerFoo')
          self.assertIsNotNone(layer)
          feature = layer.GetNextFeature()
          self.assertEqual(feature.GetFieldAsString('name'), 'bar')
          self.CheckFeatureGeometry(feature, geom)

          layer = src.GetLayerByName('layerBar')
          self.assertIsNotNone(layer)
          feature = layer.GetNextFeature()
          self.assertEqual(feature.GetFieldAsString('other_name'), 'baz')
          self.CheckFeatureGeometry(feature, geom)

  def test26EightByte64Bit(self):
    src = ogr.Open(
        '{"type": "FeatureCollection", "features":['
        '{"type": "Feature", "id": 1,'
        ' "geometry": {"type":"Point","coordinates":[1,2]},'
        ' "properties": { "intvalue" : 1, "int64" : 1234567890123, '
        '                        "intlist" : [1] }},'
        '{"type": "Feature", "id": 1234567890123,'
        ' "geometry": {"type":"Point","coordinates":[3,4]},'
        ' "properties": { "intvalue" : 1234567890123, '
        '                        "intlist" : [1, 1234567890123] }},'
        ' ]}'
    )
    self.assertIsNotNone(src)
    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)

    self.assertIsNotNone(layer.GetMetadataItem(ogr.OLMD_FID64))

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetFID(), 1)
    self.assertEqual(feature.GetField('intvalue'), 1)
    self.assertEqual(feature.GetField('int64'), 1234567890123)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetFID(), 1234567890123)
    self.assertEqual(feature.GetField('intvalue'), 1234567890123)
    self.assertEqual(feature.GetField('intlist'), [1, 1234567890123])

  def test26VsiMem64Bit(self) -> None:
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_26/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_26.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as dst:
        layer = dst.CreateLayer('test')
        self.assertEqual(
            layer.CreateField(ogr.FieldDefn('int64', ogr.OFTInteger64)), 0
        )
        self.assertEqual(
            layer.CreateField(ogr.FieldDefn('int64list', ogr.OFTInteger64List)),
            0,
        )
        feature = ogr.Feature(layer.GetLayerDefn())
        self.assertEqual(feature.SetFID(1234567890123), 0)
        feature.SetField(0, 1234567890123)
        feature.SetFieldInteger64List(1, [1234567890123])
        self.assertEqual(layer.CreateFeature(feature), 0)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)

      self.assertIn(
          '{ "type": "Feature", "id": 1234567890123, "properties": { '
          '"int64": 1234567890123, "int64list": [ 1234567890123 ] }, '
          '"geometry": null }',
          data,
      )

  def test27StringsFor64Bit(self):
    with gdal.quiet_errors():
      src = ogr.Open(
          '{"type": "FeatureCollection", "features":['
          '{"type": "Feature",'
          ' "geometry": {"type":"Point","coordinates":[1,2]},'
          ' "properties": { "intvalue" : 1 }},'
          '{"type": "Feature",'
          ' "geometry": {"type":"Point","coordinates":[3,4]},'
          ' "properties": { "intvalue" : 12345678901231234567890123 }},'
          ' ]}'
      )
    self.assertIsNotNone(src)
    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('intvalue'), 1)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('intvalue'), 9223372036854775807)

  def test35HugeCoordinates(self) -> None:
    # https://trac.osgeo.org/gdal/ticket/5377
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_35/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_35.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as dst:
        layer = dst.CreateLayer('foo')

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(1)
        geometry = ogr.Geometry(ogr.wkbPoint)
        large_negative = -1.79769313486231571e308
        geometry.AddPoint_2D(large_negative, large_negative)
        feature.SetGeometry(geometry)
        layer.CreateFeature(feature)

        # POINT (-1.79769313486232e+308 -1.79769313486232e+308)
        self.assertIn('-1.797', geometry.ExportToWkt())

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(2)
        geometry = ogr.Geometry(ogr.wkbPoint)
        geometry.AddPoint(float('-inf'), float('inf'), float('inf'))
        feature.SetGeometry(geometry)
        with gdal.quiet_errors():
          layer.CreateFeature(feature)

        self.assertEqual(geometry.ExportToWkt(), 'POINT (-inf inf inf)')

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(3)
        geometry = ogr.Geometry(ogr.wkbLineString)
        geometry.AddPoint_2D(0, 0)
        geometry.AddPoint_2D(float('-inf'), float('inf'))
        feature.SetGeometry(geometry)
        with gdal.quiet_errors():
          layer.CreateFeature(feature)

        self.assertEqual(geometry.ExportToWkt(), 'LINESTRING (0 0,-inf inf)')

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(4)
        geometry = ogr.Geometry(ogr.wkbPolygon)
        geometry2 = ogr.Geometry(ogr.wkbLinearRing)
        geometry2.AddPoint_2D(0, 0)
        geometry2.AddPoint_2D(float('-inf'), float('inf'))
        geometry.AddGeometry(geometry2)
        feature.SetGeometry(geometry)
        with gdal.quiet_errors():
          layer.CreateFeature(feature)

        self.assertEqual(geometry.ExportToWkt(), 'POLYGON ((0 0,-inf inf))')
        self.assertEqual(geometry2.ExportToWkt(), 'LINEARRING (0 0,-inf inf)')

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(5)
        geometry = ogr.Geometry(ogr.wkbMultiPoint)
        geometry2 = ogr.Geometry(ogr.wkbPoint)
        geometry2.AddPoint_2D(float('-inf'), float('inf'))
        geometry.AddGeometry(geometry2)
        feature.SetGeometry(geometry)
        with gdal.quiet_errors():
          layer.CreateFeature(feature)

        self.assertEqual(geometry.ExportToWkt(), 'MULTIPOINT (-inf inf)')
        self.assertEqual(geometry2.ExportToWkt(), 'POINT (-inf inf)')

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(6)
        geometry = ogr.Geometry(ogr.wkbMultiLineString)
        geometry2 = ogr.Geometry(ogr.wkbLineString)
        geometry2.AddPoint_2D(float('-inf'), float('inf'))
        geometry.AddGeometry(geometry2)
        feature.SetGeometry(geometry)
        with gdal.quiet_errors():
          layer.CreateFeature(feature)

        self.assertEqual(geometry.ExportToWkt(), 'MULTILINESTRING ((-inf inf))')
        self.assertEqual(geometry2.ExportToWkt(), 'LINESTRING (-inf inf)')

        feature = ogr.Feature(layer.GetLayerDefn())
        feature.SetFID(7)
        geometry = ogr.Geometry(ogr.wkbMultiPolygon)
        geometry2 = ogr.Geometry(ogr.wkbPolygon)
        geometry3 = ogr.Geometry(ogr.wkbLinearRing)
        geometry3.AddPoint_2D(float('-inf'), float('inf'))
        geometry2.AddGeometry(geometry3)
        geometry.AddGeometry(geometry2)

        self.assertEqual(geometry.ExportToWkt(), 'MULTIPOLYGON (((-inf inf)))')
        self.assertEqual(geometry2.ExportToWkt(), 'POLYGON ((-inf inf))')
        self.assertEqual(geometry3.ExportToWkt(), 'LINEARRING (-inf inf)')

        feature.SetGeometry(geometry)
        with gdal.quiet_errors():
          layer.CreateFeature(feature)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('-1.79', data)
      self.assertIn('e+308', data)
      for ident in range(2, 8):
        self.assertIn(
            f'{{ "type": "Feature", "id": {ident}, "properties": {{ }},'
            ' "geometry": null }',
            data,
        )

  def test36Utf8BomIllegal(self):
    filepath = ogr_util.GetTestFilePath('point_with_utf8bom.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)
    layer = src.GetLayer(0)
    self.CheckLayer(
        layer,
        'point_with_utf8bom',
        1,
        ogr.wkbPoint,
        0,
        (100.0, 100.0, 0.0, 0.0),
    )

  def test37Boolean(self) -> None:
    with gdal.OpenEx(
        '{"type": "FeatureCollection","features": ['
        '  { "type": "Feature", "properties": { "bool" : false, '
        '      "not_bool": false, '
        '      "bool_list" : [false, true], "notbool_list" : [false, 3]}, '
        '        "geometry": null  },'
        '  { "type": "Feature", "properties": { "bool" : true, "not_bool": 2, '
        '      "bool_list" : [true] }, "geometry": null },'
        ']}',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as src:
      layer = src.GetLayer(0)
      feature_defn = layer.GetLayerDefn()
      bool_defn = feature_defn.GetFieldIndex('bool')
      self.assertEqual(
          feature_defn.GetFieldDefn(bool_defn).GetType(), ogr.OFTInteger
      )

      self.assertEqual(
          feature_defn.GetFieldDefn(bool_defn).GetSubType(), ogr.OFSTBoolean
      )

      not_bool_defn = feature_defn.GetFieldIndex('not_bool')
      self.assertEqual(
          feature_defn.GetFieldDefn(not_bool_defn).GetSubType(), ogr.OFSTNone
      )

      bool_list_defn = feature_defn.GetFieldIndex('bool_list')
      self.assertEqual(
          feature_defn.GetFieldDefn(bool_list_defn).GetType(),
          ogr.OFTIntegerList,
      )
      self.assertEqual(
          feature_defn.GetFieldDefn(bool_list_defn).GetSubType(),
          ogr.OFSTBoolean,
      )

      not_bool_list_defn = feature_defn.GetFieldIndex('notbool_list')
      self.assertEqual(
          feature_defn.GetFieldDefn(not_bool_list_defn).GetSubType(),
          ogr.OFSTJSON,
      )

      feature = layer.GetNextFeature()
      self.assertEqual(feature.GetField('bool'), 0)
      self.assertEqual(feature.GetField('bool_list'), [0, 1])

      with gcore_util.VsimemCleanupDir('/vsimem/geojson_37/') as tmpdir:
        filepath = f'{tmpdir}/ogr_geojson_37.json'
        with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as dst:
          out_layer = dst.CreateLayer('test')
          for i in range(feature_defn.GetFieldCount()):
            out_layer.CreateField(feature_defn.GetFieldDefn(i))
          dst_feature = ogr.Feature(out_layer.GetLayerDefn())
          dst_feature.SetFrom(feature)
          out_layer.CreateFeature(dst_feature)

        data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)

    self.assertIn('{ "bool": false, "not_bool": 0, "bool_list":', data)

  def test38DateTimeTypes(self) -> None:
    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features": ['
        '  { "type": "Feature", "properties": { '
        '      "dt": "2014-11-20 12:34:56+0100", "dt2": "2014/11/20", '
        '      "date":"2014/11/20", "time":"12:34:56", '
        '      "no_dt": "2014-11-20 12:34:56+0100", '
        '      "no_dt2": "2014-11-20 12:34:56+0100" }, "geometry": null },'
        '  { "type": "Feature", "properties": { "dt": "2014/11/20", '
        '      "dt2": "2014/11/20T12:34:56Z", "date":"2014-11-20", '
        '      "time":"12:34:56", "no_dt": "foo", "no_dt2": 1 },'
        '  "geometry": null }'
        ']}',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as src:
      layer = src.GetLayer(0)
      feature_defn = layer.GetLayerDefn()

      self.assertEqual(
          feature_defn.GetFieldDefn(feature_defn.GetFieldIndex('dt')).GetType(),
          ogr.OFTDateTime,
      )
      self.assertEqual(
          feature_defn.GetFieldDefn(
              feature_defn.GetFieldIndex('dt2')
          ).GetType(),
          ogr.OFTDateTime,
      )
      self.assertEqual(
          feature_defn.GetFieldDefn(
              feature_defn.GetFieldIndex('date')
          ).GetType(),
          ogr.OFTDate,
      )
      self.assertEqual(
          feature_defn.GetFieldDefn(
              feature_defn.GetFieldIndex('time')
          ).GetType(),
          ogr.OFTTime,
      )
      self.assertEqual(
          feature_defn.GetFieldDefn(
              feature_defn.GetFieldIndex('no_dt')
          ).GetType(),
          ogr.OFTString,
      )
      self.assertEqual(
          feature_defn.GetFieldDefn(
              feature_defn.GetFieldIndex('no_dt2')
          ).GetType(),
          ogr.OFTString,
      )

      feature = layer.GetNextFeature()
      self.assertEqual(feature.GetField('dt'), '2014/11/20 12:34:56+01')
      self.assertEqual(feature.GetField('dt2'), '2014/11/20 00:00:00')
      self.assertEqual(feature.GetField('date'), '2014/11/20')
      self.assertEqual(feature.GetField('time'), '12:34:56')

      feature = layer.GetNextFeature()
      self.assertEqual(feature.GetField('dt'), '2014/11/20 00:00:00')
      self.assertEqual(feature.GetField('dt2'), '2014/11/20 12:34:56+00')
      self.assertEqual(feature.GetField('date'), '2014/11/20')
      self.assertEqual(feature.GetField('time'), '12:34:56')

      with gcore_util.VsimemCleanupDir('/vsimem/geojson_38/') as tmpdir:
        out_path = f'{tmpdir}/out.json'
        # dummy NATIVE_DATA so that input values are not copied directly.
        with gdal.VectorTranslate(
            out_path, src, options='-lco NATIVE_DATA=dummy -of GeoJSON'
        ):
          pass
        data = gcore_util.vsi_read_file_as_string(out_path, max_size=10000)
        self.assertIn(
            '"dt": "2014-11-20T12:34:56+01:00", "dt2": "2014-11-20T00:00:00",'
            ' "date": "2014-11-20", "time": "12:34:56"',
            data,
        )

    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features": ['
        '{ "type": "Feature", "properties": { '
        '"dt": "2014-11-20 12:34:56+0100", "dt2": "2014\\/11\\/20", '
        '"date":"2014\\/11\\/20", "time":"12:34:56", '
        '"no_dt": "2014-11-20 12:34:56+0100", '
        '"no_dt2": "2014-11-20 12:34:56+0100" }, "geometry": null }'
        '] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
        open_options=['DATE_AS_STRING=YES'],
    ) as ds_str:
      lyr_str = ds_str.GetLayer(0)
      defn_str = lyr_str.GetLayerDefn()
      for i in range(defn_str.GetFieldCount()):
        self.assertEqual(defn_str.GetFieldDefn(i).GetType(), ogr.OFTString)

  def test39TopObjectLevel(self):
    src = ogr.Open(
        '{"type": "FeatureCollection", "features": ['
        '{ "type": "Feature", "id" : "foo", "properties": { "bar" : "baz" }, '
        '"geometry": null },'
        '] }'
    )
    layer = src.GetLayer(0)
    feature_defn = layer.GetLayerDefn()
    self.assertEqual(feature_defn.GetFieldDefn(0).GetName(), 'id')
    self.assertEqual(feature_defn.GetFieldDefn(0).GetType(), ogr.OFTString)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('id'), 'foo')
    self.assertEqual(feature.GetField('bar'), 'baz')

  def test39TopObjectLevelPropertiesIdHasPrecedence(self):
    src = ogr.Open(
        '{"type": "FeatureCollection", "features": ['
        '  { "type": "Feature", "id" : "foo", "properties": { "id" : 6 }, '
        '    "geometry": null },'
        ']}'
    )
    layer = src.GetLayer(0)
    feature_defn = layer.GetLayerDefn()
    self.assertEqual(feature_defn.GetFieldDefn(0).GetName(), 'id')
    self.assertEqual(feature_defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('id'), 6)

  def test39TopObjectLevelPropertiesIdHasPrecedencePart2(self):
    ds = ogr.Open(
        '{"type": "FeatureCollection", "features": ['
        '  { "type": "Feature", "id" : "foo", "properties": { "id" : "baz" }, '
        '    "geometry": null },'
        ']}'
    )
    layer = ds.GetLayer(0)
    feature_defn = layer.GetLayerDefn()
    self.assertEqual(feature_defn.GetFieldDefn(0).GetName(), 'id')
    self.assertEqual(feature_defn.GetFieldDefn(0).GetType(), ogr.OFTString)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('id'), 'baz')

  def test39TopObjectLevelExtendedIds(self) -> None:
    # id and properties.ID (#6538)
    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features": ['
        '{ "type": "Feature", "id" : 1, "properties": { "ID": 2 }, '
        '"geometry": null }] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayer(0)
      defn = lyr.GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetName(), 'ID')
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)
      feat = lyr.GetNextFeature()
      self.assertEqual(feat.GetFID(), 1)
      self.assertEqual(feat.GetField('ID'), 2)

    # Test handling of duplicated id
    gdal.ErrorReset()
    with (
        gdal.quiet_errors(),
        gdal.OpenEx(
            '{"type": "FeatureCollection", "features": ['
            '{ "type": "Feature", "id" : 1, "properties": { "foo": "bar" }, '
            '"geometry": null },'
            '{ "type": "Feature", "id" : 1, "properties": { "foo": "baz" }, '
            '"geometry": null },'
            '{ "type": "Feature", "id" : 2, "properties": { "foo": "baw" }, '
            '"geometry": null }] }',
            gdal.OF_VECTOR | gdal.OF_READONLY,
        ) as ds,
    ):
      self.assertEqual(gdal.GetLastErrorType(), gdal.CE_Warning)
      self.assertIn('id', gdal.GetLastErrorMsg().lower())
      lyr = ds.GetLayer(0)
      for expected_fid, expected_foo in [(1, 'bar'), (2, 'baz'), (3, 'baw')]:
        feat = lyr.GetNextFeature()
        self.assertEqual(feat.GetFID(), expected_fid)
        self.assertEqual(feat.GetField('foo'), expected_foo)

    # Negative id
    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features": ['
        '{ "type": "Feature", "id" : -1, "properties": { "foo": "bar" }, '
        '"geometry": null }] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayer(0)
      defn = lyr.GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetName(), 'id')
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)
      self.assertEqual(lyr.GetNextFeature().GetField('id'), -1)

    # Negative id 64bit
    for first_id, second_id in [(-1234567890123, -2), (-2, -1234567890123)]:
      with (
          self.subTest(first_id=first_id, second_id=second_id),
          gdal.OpenEx(
              '{"type": "FeatureCollection", "features": ['
              f'{{ "type": "Feature", "id" : {first_id}, '
              '"properties": { "foo": "bar" }, "geometry": null },'
              f'{{ "type": "Feature", "id" : {second_id}, '
              '"properties": { "foo": "baz" }, "geometry": null }] }}',
              gdal.OF_VECTOR | gdal.OF_READONLY,
          ) as ds,
      ):
        lyr = ds.GetLayer(0)
        defn = lyr.GetLayerDefn()
        self.assertEqual(defn.GetFieldDefn(0).GetName(), 'id')
        self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger64)
        self.assertEqual(lyr.GetNextFeature().GetField('id'), first_id)

    # Positive and then negative id
    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features": ['
        '{ "type": "Feature", "id" : 1, "properties": { "foo": "baz" }, '
        '"geometry": null },'
        '{ "type": "Feature", "id" : -1, "properties": { "foo": "bar" }, '
        '"geometry": null }] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayer(0)
      defn = lyr.GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetName(), 'id')
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)
      self.assertEqual(lyr.GetNextFeature().GetField('id'), 1)

    # Mix of int and string id
    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features": ['
        '{ "type": "Feature", "id" : -2, "properties": { "foo": "baz" }, '
        '"geometry": null },'
        '{ "type": "Feature", "id" : "str", "properties": { "foo": "bar" }, '
        '"geometry": null },'
        '{ "type": "Feature", "id" : -3, "properties": { "foo": "baz" }, '
        '"geometry": null }] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayer(0)
      defn = lyr.GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetName(), 'id')
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTString)
      self.assertEqual(lyr.GetNextFeature().GetField('id'), '-2')

  def test40NestedAttributes(self):
    src = gdal.OpenEx(
        '{'
        '  "type": "FeatureCollection",'
        '  "features" :'
        '  ['
        '    {'
        '      "type": "Feature",'
        '      "geometry": {'
        '        "type": "Point",'
        '        "coordinates": [ 2, 49 ]'
        '      },'
        '      "properties": {'
        '        "a_property": 1,'
        '        "some_object": {'
        '          "a_property": 1,'
        '          "another_property": 2'
        '        }'
        '      }'
        '    },'
        '    {'
        '      "type": "Feature",'
        '      "geometry": {'
        '        "type": "Point",'
        '        "coordinates": [ 2, 49 ]'
        '      },'
        '      "properties": {'
        '        "a_property": "foo",'
        '        "some_object": {'
        '          "a_property": 1,'
        '          "another_property": 2.34'
        '        }'
        '      }'
        '    }'
        '  ]'
        '}',
        gdal.OF_VECTOR,
        open_options=[
            'FLATTEN_NESTED_ATTRIBUTES=YES',
            'NESTED_ATTRIBUTE_SEPARATOR=.',
        ],
    )
    layer = src.GetLayer()
    layer.GetNextFeature()
    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('a_property'), 'foo')
    self.assertEqual(feature.GetField('some_object.a_property'), 1)
    self.assertEqual(feature.GetField('some_object.another_property'), 2.34)

  def test41CreateGeometryFromJsonDefaultWgs84(self):
    geometry = ogr.CreateGeometryFromJson(
        '{ "type": "Point", "coordinates" : [ 2, 49] }'
    )
    self.assertIsNotNone(geometry)
    self.assertEqual(geometry.ExportToWkt(), 'POINT (2 49)')

    srs = geometry.GetSpatialReference()
    self.assertIn('WGS 84', srs.ExportToWkt())

  def test41CreateGeometryFromJsonExplicitCrs(self):
    geometry = ogr.CreateGeometryFromJson(
        '{ "type": "Point", "coordinates" : [ 2, 49], '
        '"crs": { "type": "name", "properties": { '
        '"name": "urn:ogc:def:crs:EPSG::4322" } } }'
    )

    srs = geometry.GetSpatialReference()
    self.assertIn('4322', srs.ExportToWkt())

    geometry_null_crs = ogr.CreateGeometryFromJson(
        '{ "type": "Point", "coordinates" : [ 2, 49], "crs": null }'
    )
    self.assertFalse(geometry_null_crs.GetSpatialReference())

  def test42EsriFeatureServiceScrolling(self) -> None:
    result_offset_0 = (
        '{ "type":"FeatureCollection",'
        '  "properties" : {'
        '    "exceededTransferLimit" : true'
        '  },'
        '  "features" :'
        '  ['
        '    {'
        '      "type": "Feature",'
        '      "geometry": {'
        '        "type": "Point",'
        '        "coordinates": [ 2, 49 ]'
        '      },'
        '      "properties": {'
        '        "id": 1,'
        '        "a_property": 1,'
        '      }'
        '    } ] }'
    )

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_42/') as tmpdir:
      filepath1 = f'{tmpdir}/test1.json?resultRecordCount=1'
      gdal.FileFromMemBuffer(filepath1, result_offset_0)
      with gdal.OpenEx(filepath1, gdal.OF_VECTOR | gdal.OF_READONLY) as src:
        layer = src.GetLayer(0)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 1)
        self.assertIsNone(layer.GetNextFeature())

      filepath2 = f'{tmpdir}/test2.json?resultRecordCount=10'
      gdal.FileFromMemBuffer(filepath2, result_offset_0)
      with (
          gdal.quiet_errors(),
          gdal.OpenEx(filepath2, gdal.OF_VECTOR | gdal.OF_READONLY) as src,
      ):
        layer = src.GetLayer(0)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertIsNone(layer.GetNextFeature())

      base3 = f'{tmpdir}/test3.json'
      filepath3_a = base3 + '?'
      filepath3_b = base3 + '?resultRecordCount=1&resultOffset=0'
      gdal.FileFromMemBuffer(filepath3_a, result_offset_0)
      gdal.FileFromMemBuffer(filepath3_b, result_offset_0)
      with gdal.OpenEx(filepath3_a, gdal.OF_VECTOR | gdal.OF_READONLY) as src:
        layer = src.GetLayer(0)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 1)
        self.assertIsNone(layer.GetNextFeature())
        layer.ResetReading()
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 1)

  def test43FeatureWithoutGeometry(self):
    src = ogr.Open(
        '{"type": "FeatureCollection", "features":['
        '{"type": "Feature", "properties": {"foo": "bar"}}]}'
    )

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetFieldAsString('foo'), 'bar')

  def _check_topo_geometry(
      self, actual: ogr.Feature | ogr.Geometry, expected: ogr.Geometry
  ) -> None:
    """Checks 2D topological geometry and dimension equality."""
    geom = (
        actual.GetGeometryRef() if isinstance(actual, ogr.Feature) else actual
    )
    self.assertIsNotNone(geom)
    self.assertEqual(geom.GetGeometryName(), expected.GetGeometryName())
    self.assertEqual(
        geom.GetCoordinateDimension(), expected.GetCoordinateDimension()
    )
    if geom.IsEmpty() or expected.IsEmpty():
      self.assertEqual(geom.IsEmpty(), expected.IsEmpty())
      return
    if (
        geom.IsValid()
        and expected.IsValid()
        and geom.Within(expected)
        and expected.Within(geom)
    ):
      return
    self.CheckFeatureGeometry(geom, expected)

  def _compare_layers(
      self,
      lyr: ogr.Layer,
      lyr_ref: ogr.Layer,
      json_promoted_fields: frozenset[str] = frozenset(),
  ) -> None:
    defn = lyr.GetLayerDefn()
    defn_ref = lyr_ref.GetLayerDefn()
    self.assertEqual(defn.GetFieldCount(), defn_ref.GetFieldCount())
    for i in range(defn.GetFieldCount()):
      fld = defn.GetFieldDefn(i)
      fld_ref = defn_ref.GetFieldDefn(i)
      name = fld.GetNameRef()
      self.assertEqual(name, fld_ref.GetNameRef())
      self.assertEqual(fld.GetType(), fld_ref.GetType())
      if name in json_promoted_fields:
        self.assertEqual(fld.GetSubType(), ogr.OFSTJSON, msg=f'field={name}')
      else:
        self.assertEqual(
            fld.GetSubType(), fld_ref.GetSubType(), msg=f'field={name}'
        )
      self.assertEqual(fld.GetWidth(), fld_ref.GetWidth())
      self.assertEqual(fld.GetPrecision(), fld_ref.GetPrecision())

    lyr.ResetReading()
    lyr_ref.ResetReading()
    while True:
      feat = lyr.GetNextFeature()
      feat_ref = lyr_ref.GetNextFeature()
      if feat is None or feat_ref is None:
        self.assertIsNone(feat)
        self.assertIsNone(feat_ref)
        break
      self.assertEqual(feat.GetFID(), feat_ref.GetFID())
      for i in range(defn.GetFieldCount()):
        self.assertEqual(feat.IsFieldNull(i), feat_ref.IsFieldNull(i))
        self.assertEqual(feat.IsFieldSet(i), feat_ref.IsFieldSet(i))
        self.assertEqual(feat.GetField(i), feat_ref.GetField(i))
      ref_geom = feat_ref.GetGeometryRef()
      if ref_geom is None:
        self.assertIsNone(feat.GetGeometryRef())
      else:
        self._check_topo_geometry(feat, ref_geom)

  def test_null_feature_in_collection_raises(self) -> None:
    # Upstream: test_ogr_geojson_44
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(RuntimeError, r'Failed to read GeoJSON data'),
    ):
      gdal.OpenEx(
          '{"type": "FeatureCollection", "features":[ null ]}',
          gdal.OF_VECTOR | gdal.OF_READONLY,
      )

  def test_native_data_round_trip(self) -> None:
    # Upstream: test_ogr_geojson_45
    content = (
        '{"type": "FeatureCollection", "foo": "bar", "bar": "baz",'
        ' "features":[ { "type": "Feature", '
        '"foo": ["bar", "baz", 1.0, true, false,[],{}], '
        '"properties": { "myprop": "myvalue" }, "geometry": null } ]}'
    )
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_45/') as tmpdir:
      mem_file = f'{tmpdir}/ogr_geojson_45.json'
      gdal.FileFromMemBuffer(mem_file, content)
      for source_name, path_or_json, expected_strs in (
          (
              'inline',
              content,
              (
                  (
                      '{ "type": "Feature", "foo": [ "bar", "baz", 1.000000,'
                      ' true, false, [ ], { } ], "properties": { "myprop":'
                      ' "myvalue" }, "geometry": null }'
                  ),
                  (
                      '{ "type": "Feature", "foo": [ "bar", "baz", 1.0, true,'
                      ' false, [ ], { } ], "properties": { "myprop":'
                      ' "myvalue" }, "geometry": null }'
                  ),
              ),
          ),
          (
              'vsimem',
              mem_file,
              (
                  (
                      '{"type":"Feature","foo":["bar","baz",1.0,true,false,[],{}],'
                      '"properties":{"myprop":"myvalue"},"geometry":null}'
                  ),
              ),
          ),
      ):
        with (
            self.subTest(source=source_name),
            gdal.OpenEx(
                path_or_json,
                gdal.OF_VECTOR | gdal.OF_READONLY,
                open_options=['NATIVE_DATA=YES'],
            ) as ds,
        ):
          lyr = ds.GetLayer(0)
          self.assertEqual(
              lyr.GetMetadataItem('NATIVE_DATA', 'NATIVE_DATA'),
              '{ "foo": "bar", "bar": "baz" }',
          )
          self.assertEqual(
              lyr.GetMetadataItem('NATIVE_MEDIA_TYPE', 'NATIVE_DATA'),
              'application/vnd.geo+json',
          )
          f = lyr.GetNextFeature()
          self.assertIn(f.GetNativeData(), expected_strs)
          self.assertEqual(f.GetNativeMediaType(), 'application/vnd.geo+json')

      out_file = f'{tmpdir}/ogr_geojson_45_write.json'
      with self.driver.Create(out_file, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer(
            'test',
            options=[
                (
                    'NATIVE_DATA={ "type": "ignored", "bbox": [ 0, 0, 0, 0 ],'
                    ' "foo": "bar", "bar": "baz", "features": "ignored" }'
                ),
                'NATIVE_MEDIA_TYPE=application/vnd.geo+json',
            ],
        )
        f = ogr.Feature(lyr.GetLayerDefn())
        json_geom = (
            '{ "type": "GeometryCollection", "foo_gc": "bar_gc", '
            '"geometries" : ['
            '{ "type": "Point", "foo_point": "bar_point", '
            '"coordinates": [0,1,2, 3] },'
            '{ "type": "LineString", "foo_linestring": "bar_linestring", '
            '"coordinates": [[0,1,2, 4]] },'
            '{ "type": "MultiPoint", "foo_multipoint": "bar_multipoint", '
            '"coordinates": [[0,1,2, 5]] },'
            '{ "type": "MultiLineString", '
            '"foo_multilinestring": "bar_multilinestring", '
            '"coordinates": [[[0,1,2, 6]]] },'
            '{ "type": "Polygon", "foo_polygon": "bar_polygon", '
            '"coordinates": [[[0,1,2, 7]]] },'
            '{ "type": "MultiPolygon", "foo_multipolygon": "bar_multipolygon", '
            '"coordinates": [[[[0,1,2, 8]]]] }'
            '] }'
        )
        f.SetNativeData(
            '{ "type": "ignored", "bbox": "ignored", "properties" : "ignored",'
            f' "foo_feature": "bar_feature", "geometry": {json_geom} }}'
        )
        f.SetNativeMediaType('application/vnd.geo+json')
        with gdal.quiet_errors():  # warns on 4D coordinates
          f.SetGeometry(ogr.CreateGeometryFromJson(json_geom))
        lyr.CreateFeature(f)

      parsed = json.loads(
          gcore_util.vsi_read_file_as_string(out_file, max_size=10000)
      )
      self.assertEqual(parsed['bbox'], [0, 1, 2, 0, 1, 2])
      self.assertEqual(parsed['foo'], 'bar')
      self.assertEqual(parsed['bar'], 'baz')
      feat_json = parsed['features'][0]
      self.assertEqual(feat_json['foo_feature'], 'bar_feature')
      gc = feat_json['geometry']
      self.assertEqual(gc['foo_gc'], 'bar_gc')
      expected_subgeoms = [
          ('foo_point', 'bar_point', [0, 1, 2, 3]),
          ('foo_linestring', 'bar_linestring', [[0, 1, 2, 4]]),
          ('foo_multipoint', 'bar_multipoint', [[0, 1, 2, 5]]),
          ('foo_multilinestring', 'bar_multilinestring', [[[0, 1, 2, 6]]]),
          ('foo_polygon', 'bar_polygon', [[[0, 1, 2, 7]]]),
          ('foo_multipolygon', 'bar_multipolygon', [[[[0, 1, 2, 8]]]]),
      ]
      for idx, (key, val, coords) in enumerate(expected_subgeoms):
        self.assertEqual(gc['geometries'][idx][key], val)
        self.assertEqual(gc['geometries'][idx]['coordinates'], coords)

      # Native support with string and numeric id.
      for idx, id_json in enumerate(('"foobarbaz"', '1234657890123')):
        with (
            self.subTest(id_json=id_json),
            gdal.OpenEx(
                '{\n'
                '"type": "FeatureCollection",\n'
                '"features": [\n'
                '{ "type": "Feature",\n'
                f'  "id": {id_json},\n'
                '  "properties": {},\n'
                '  "geometry": null\n'
                '}\n'
                ']\n'
                '}\n',
                gdal.OF_VECTOR | gdal.OF_READONLY,
                open_options=['NATIVE_DATA=YES'],
            ) as src_ds,
        ):
          id_out = f'{tmpdir}/out_id_{idx}.json'
          with gdal.VectorTranslate(id_out, src_ds, format='GeoJSON'):
            pass
          got = gcore_util.vsi_read_file_as_string(id_out, max_size=10000)
          expected = (
              '{\n'
              '"type": "FeatureCollection",\n'
              '"features": [\n'
              f'{{ "type": "Feature", "id": {id_json}, "properties": {{ }},'
              ' "geometry": null }\n'
              ']\n'
              '}\n'
          )
          self.assertEqual(json.loads(got), json.loads(expected))

  def test_write_json_string_property(self) -> None:
    # Upstream: test_ogr_geojson_46
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_46/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_46.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test')
        lyr.CreateField(ogr.FieldDefn('myprop'))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['myprop'] = '{ "a": "b" }'
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('{ "myprop": { "a": "b" } }', data)
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        fld = ds.GetLayer(0).GetLayerDefn().GetFieldDefn(0)
        self.assertEqual(fld.GetType(), ogr.OFTString)
        self.assertEqual(fld.GetSubType(), ogr.OFSTJSON)

  def test_update_and_append_feature_collection(self) -> None:
    # Upstream: test_ogr_geojson_47
    # Update from inline definition not supported.
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(
            RuntimeError, r'Update from inline definition not supported'
        ),
    ):
      gdal.OpenEx(
          '{"type": "FeatureCollection", "features":[]}',
          gdal.OF_VECTOR | gdal.OF_UPDATE,
      )

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_47/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_47.json'
      gdal.FileFromMemBuffer(
          filepath,
          '{"type": "FeatureCollection", "foo": "bar",'
          ' "features":[ { "type": "Feature", "bar": "baz", "properties":'
          ' { "myprop": "myvalue" }, "geometry": null } ]}',
      )

      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        f = lyr.GetNextFeature()
        f.SetField('myprop', 'another_value')
        lyr.SetFeature(f)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('"foo": "bar"', data)
      self.assertIn('"bar": "baz"', data)
      self.assertNotIn('crs', data)
      self.assertIn('"myprop": "another_value"', data)

      # Test append support.
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(ogr.CreateGeometryFromWkt('POINT(1 2)'))
        lyr.CreateFeature(f)
        self.assertEqual(f.GetFID(), 1)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(ogr.CreateGeometryFromWkt('POINT(2 3)'))
        lyr.CreateFeature(f)
        f = lyr.GetNextFeature()
        self.assertEqual(f.GetFID(), 0)

      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(ogr.CreateGeometryFromWkt('POINT(4 5)'))
        lyr.CreateFeature(f)
        f.SetField('myprop', 'value_of_point_4_5')
        lyr.SetFeature(f)

      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 4)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('"foo": "bar"', data)
      self.assertIn('"bar": "baz"', data)
      self.assertNotIn('crs', data)
      self.assertIn('"myprop": "another_value"', data)
      self.assertIn('"myprop": "value_of_point_4_5"', data)
      self.assertNotIn('id', data)

      # Appending to empty array, array ending with null, trailing key, and
      # OGR_GEOJSON_REWRITE_IN_PLACE=YES.
      for idx, initial_json in enumerate((
          '{ "type": "FeatureCollection", "features": []}',
          '{ "type": "FeatureCollection", "features": [ null ]}',
          '{ "type": "FeatureCollection", "features": [], "something": "else"}',
      )):
        with self.subTest(initial_json=initial_json):
          append_path = f'{tmpdir}/append_{idx}.json'
          gdal.FileFromMemBuffer(append_path, initial_json)
          with gdal.OpenEx(append_path, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
            lyr = ds.GetLayer(0)
            lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))
          with gdal.OpenEx(
              append_path, gdal.OF_VECTOR | gdal.OF_READONLY
          ) as ds:
            self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 1)
          if 'something' in initial_json:
            self.assertIn(
                'something',
                gcore_util.vsi_read_file_as_string(append_path, max_size=10000),
            )

      with gdal.config_option('OGR_GEOJSON_REWRITE_IN_PLACE', 'YES'):
        inplace_path = f'{tmpdir}/inplace.json'
        gdal.FileFromMemBuffer(
            inplace_path,
            '{ "type": "FeatureCollection", "bbox": [0,0,0,0], "features":'
            ' [ { "type": "Feature", "geometry": { "type": "Point",'
            ' "coordinates": [0,0]} } ]}',
        )
        with gdal.OpenEx(inplace_path, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
          lyr = ds.GetLayer(0)
          lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))
        with gdal.OpenEx(inplace_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
          self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 2)

        data = gcore_util.vsi_read_file_as_string(inplace_path, max_size=10000)
        self.assertIn('bbox', data)

  def test_update_single_feature_preserves_foreign_members(self) -> None:
    # Upstream: test_ogr_geojson_48
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_48/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_48.json'
      gdal.FileFromMemBuffer(
          filepath,
          '{ "type": "Feature", "bar": "baz", "bbox": [2,49,2,49],'
          ' "properties": { "myprop": "myvalue" },'
          ' "geometry": {"type": "Point", "coordinates": [ 2, 49]} }',
      )
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        f = lyr.GetNextFeature()
        f.SetField('myprop', 'another_value')
        f.SetGeometry(ogr.CreateGeometryFromWkt('POINT (3 50)'))
        lyr.SetFeature(f)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('"bar": "baz"', data)
      self.assertIn('"bbox": [ 3.0, 50.0, 3.0, 50.0 ]', data)
      self.assertNotIn('crs', data)
      self.assertNotIn('FeatureCollection', data)
      self.assertIn('"myprop": "another_value"', data)

  def test_update_feature_persists_on_close(self) -> None:
    with gcore_util.VsimemCleanupDir(
        '/vsimem/geojson_upd_feat_close/'
    ) as tmpdir:
      filename = f'{tmpdir}/test.json'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test')
        lyr.CreateField(ogr.FieldDefn('int64list', ogr.OFTInteger64List))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['int64list'] = [123456790123, -123456790123]
        lyr.CreateFeature(f)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetFID(0)
        f['int64list'] = [-123456790123, 123456790123]
        lyr.UpdateFeature(f, [0], [], False)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        f = ds.GetLayer(0).GetNextFeature()
        self.assertEqual(f['int64list'], [-123456790123, 123456790123])

  def test_update_feature_visible_before_and_after_sync(self) -> None:
    with gcore_util.VsimemCleanupDir(
        '/vsimem/geojson_upd_feat_sync/'
    ) as tmpdir:
      filename = f'{tmpdir}/test.json'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test')
        lyr.CreateField(ogr.FieldDefn('int64list', ogr.OFTInteger64List))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['int64list'] = [123456790123, -123456790123]
        lyr.CreateFeature(f)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetFID(0)
        f['int64list'] = [-123456790123, 123456790123]
        lyr.UpdateFeature(f, [0], [], False)
        lyr.ResetReading()
        self.assertEqual(
            lyr.GetNextFeature()['int64list'], [-123456790123, 123456790123]
        )
        lyr.SyncToDisk()
        lyr.ResetReading()
        self.assertEqual(
            lyr.GetNextFeature()['int64list'], [-123456790123, 123456790123]
        )

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        f = ds.GetLayer(0).GetNextFeature()
        self.assertEqual(f['int64list'], [-123456790123, 123456790123])

  def test_array_as_string_open_option(self) -> None:
    # Upstream: test_ogr_geojson_49
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_49/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_49.json'
      gdal.FileFromMemBuffer(
          filepath,
          '{ "type": "Feature", "properties": { "foo": ["bar"] },'
          ' "geometry": null }',
      )
      with gdal.OpenEx(
          filepath,
          gdal.OF_VECTOR | gdal.OF_READONLY,
          open_options=['ARRAY_AS_STRING=YES'],
      ) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(
            lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTString
        )
        f = lyr.GetNextFeature()
        self.assertEqual(f['foo'], '[ "bar" ]')

  def test_significant_figures_and_coordinate_precision(self) -> None:
    # Upstream: test_ogr_geojson_50
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_50/') as tmpdir:
      default_path = f'{tmpdir}/default.json'
      with self.driver.Create(default_path, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test')
        lyr.CreateField(ogr.FieldDefn('val', ogr.OFTReal))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['val'] = 1.23456789012456
        lyr.CreateFeature(f)
        f = ogr.Feature(lyr.GetLayerDefn())
        f['val'] = 5268.813
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(default_path, max_size=10000)
      self.assertIn('"val": 1.23456789012456', data)
      self.assertIn('"val": 5268.813 ', data)
      parsed = json.loads(data)
      self.assertEqual(
          parsed['features'][0]['properties']['val'], 1.23456789012456
      )
      self.assertEqual(parsed['features'][1]['properties']['val'], 5268.813)

      sig17_path = f'{tmpdir}/sig17.json'
      with self.driver.Create(sig17_path, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test', options=['SIGNIFICANT_FIGURES=17'])
        lyr.CreateField(ogr.FieldDefn('val', ogr.OFTReal))
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(
            ogr.CreateGeometryFromWkt('POINT (0.0000123456789012456 0)')
        )
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(sig17_path, max_size=10000)
      self.assertIn('1.23456789012456e-05', data)
      parsed = json.loads(data)
      self.assertAlmostEqual(
          parsed['features'][0]['geometry']['coordinates'][0],
          0.0000123456789012456,
          delta=1e-19,
      )

      prec15_path = f'{tmpdir}/prec15_sig17.json'
      with self.driver.Create(prec15_path, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer(
            'test',
            options=['COORDINATE_PRECISION=15', 'SIGNIFICANT_FIGURES=17'],
        )
        lyr.CreateField(ogr.FieldDefn('val', ogr.OFTReal))
        f = ogr.Feature(lyr.GetLayerDefn())
        f['val'] = 1.23456789012456
        f.SetGeometry(
            ogr.CreateGeometryFromWkt('POINT (0.0000123456789012456 0)')
        )
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(prec15_path, max_size=10000)
      self.assertIn('0.000012345678901', data)
      self.assertIn('"val": 1.23456789012456', data)

  def test_empty_geometries_round_trip(self) -> None:
    # Upstream: test_ogr_geojson_51
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_51/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_51.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test')
        lyr.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        wkts = [
            'POINT EMPTY',
            'LINESTRING EMPTY',
            'POLYGON EMPTY',
            'MULTIPOINT EMPTY',
            'MULTILINESTRING EMPTY',
            'MULTIPOLYGON EMPTY',
            'GEOMETRYCOLLECTION EMPTY',
        ]
        for idx, wkt in enumerate(wkts, 1):
          f = ogr.Feature(lyr.GetLayerDefn())
          f['id'] = idx
          f.SetGeometry(ogr.CreateGeometryFromWkt(wkt))
          lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn('{ "id": 1 }, "geometry": null', data)
      self.assertIn(
          '{ "id": 2 }, "geometry": { "type": "LineString", "coordinates":'
          ' [ ] } }',
          data,
      )
      self.assertIn(
          '{ "id": 3 }, "geometry": { "type": "Polygon", "coordinates": [ ]'
          ' } }',
          data,
      )
      self.assertIn(
          '{ "id": 4 }, "geometry": { "type": "MultiPoint", "coordinates":'
          ' [ ] } }',
          data,
      )
      self.assertIn(
          '{ "id": 5 }, "geometry": { "type": "MultiLineString",'
          ' "coordinates": [ ] } }',
          data,
      )
      self.assertIn(
          '{ "id": 6 }, "geometry": { "type": "MultiPolygon", "coordinates":'
          ' [ ] } }',
          data,
      )
      self.assertIn(
          '{ "id": 7 }, "geometry": { "type": "GeometryCollection",'
          ' "geometries": [ ] } }',
          data,
      )

      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        feats = list(ds.GetLayer(0))
        self.assertLen(feats, 7)
        self.assertEqual(feats[0]['id'], 1)
        self.assertIsNone(feats[0].GetGeometryRef())
        expected_types = [
            ogr.wkbLineString,
            ogr.wkbPolygon,
            ogr.wkbMultiPoint,
            ogr.wkbMultiLineString,
            ogr.wkbMultiPolygon,
            ogr.wkbGeometryCollection,
        ]
        for idx, (f, exp_type) in enumerate(zip(feats[1:], expected_types), 2):
          self.assertEqual(f['id'], idx)
          geom = f.GetGeometryRef()
          self.assertIsNotNone(geom)
          self.assertEqual(geom.GetGeometryType(), exp_type)
          self.assertTrue(geom.IsEmpty())

  def test_null_field_values_type_inference(self) -> None:
    # Upstream: test_ogr_geojson_52
    filepath = ogr_util.GetTestFilePath('geojson/nullvalues.geojson')
    with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      self.assertEqual(ds.GetDriver().ShortName.lower(), DRIVER)
      self.assertEqual(ds.GetLayerCount(), 1)
      lyr = ds.GetLayerByName('nullvalues')
      self.assertIsNotNone(lyr)
      defn = lyr.GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetNameRef(), 'int')
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)
      self.assertEqual(defn.GetFieldDefn(1).GetNameRef(), 'string')
      self.assertEqual(defn.GetFieldDefn(1).GetType(), ogr.OFTString)
      self.assertEqual(defn.GetFieldDefn(2).GetNameRef(), 'double')
      self.assertEqual(defn.GetFieldDefn(2).GetType(), ogr.OFTReal)

  def test_write_zm_geometry_drops_m_coordinate(self) -> None:
    # Upstream: test_ogr_geojson_53
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_53/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_53.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test')
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(ogr.CreateGeometryFromWkt('POINT ZM (1 2 3 4)'))
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)
      self.assertIn(
          '{ "type": "Point", "coordinates": [ 1.0, 2.0, 3.0 ] }', data
      )

  def test_null_first_feature_field_type_inference(self) -> None:
    # Upstream: test_ogr_geojson_54
    with gdal.OpenEx(
        '{\n'
        '   "type": "FeatureCollection",\n'
        '  "features": [\n'
        '      { "type": "Feature", "properties": { "int": null,'
        ' "string": null, "double": null, "dt" : null, "boolean": null,'
        ' "null": null }, "geometry": null },\n'
        '      { "type": "Feature", "properties": { "int": 168,'
        ' "string": "string", "double": 1.23, "dt" : "2016-05-18T12:34:56Z",'
        ' "boolean": true }, "geometry": null }\n'
        '  ]\n'
        '}\n',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      defn = ds.GetLayer(0).GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)
      self.assertEqual(defn.GetFieldDefn(1).GetType(), ogr.OFTString)
      self.assertEqual(defn.GetFieldDefn(2).GetType(), ogr.OFTReal)
      self.assertEqual(defn.GetFieldDefn(3).GetType(), ogr.OFTDateTime)
      self.assertEqual(defn.GetFieldDefn(4).GetType(), ogr.OFTInteger)
      self.assertEqual(defn.GetFieldDefn(4).GetSubType(), ogr.OFSTBoolean)
      self.assertEqual(defn.GetFieldDefn(4).GetWidth(), 1)
      self.assertEqual(defn.GetFieldDefn(5).GetType(), ogr.OFTString)

  def test_rfc7946_bbox_winding_and_foreign_members(self) -> None:
    # Upstream: test_ogr_geojson_55
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_55/') as tmpdir:
      points_path = f'{tmpdir}/points.json'
      with gdal.VectorTranslate(
          points_path,
          '{"type": "FeatureCollection", "features": [{ "type": "Feature",'
          ' "id": 123, "properties": {}, "geometry": { "type": "Point",'
          ' "coordinates": [2.123456789, 49] } },{ "type": "Feature", "id":'
          ' 124, "properties": {}, "geometry": { "type": "Point",'
          ' "coordinates": [3, 50] } }]}',
          options=(
              '-f GeoJSON -lco RFC7946=YES -lco WRITE_BBOX=YES -preserve_fid'
          ),
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(points_path, max_size=10000)
      expected = {
          'type': 'FeatureCollection',
          'bbox': [2.1234568, 49.0, 3.0, 50.0],
          'features': [
              {
                  'type': 'Feature',
                  'id': 123,
                  'properties': {},
                  'bbox': [2.1234568, 49.0, 2.1234568, 49.0],
                  'geometry': {
                      'type': 'Point',
                      'coordinates': [2.1234568, 49.0],
                  },
              },
              {
                  'type': 'Feature',
                  'id': 124,
                  'properties': {},
                  'bbox': [3.0, 50.0, 3.0, 50.0],
                  'geometry': {'type': 'Point', 'coordinates': [3.0, 50.0]},
              },
          ],
      }
      self.assertEqual(json.loads(got), expected)

      # Test polygon winding order.
      winding_path = f'{tmpdir}/winding.json'
      with gdal.VectorTranslate(
          winding_path,
          '{"type": "FeatureCollection", "features": ['
          '{ "type": "Feature", "geometry": { "type": "Polygon",'
          ' "coordinates": [[[2,49],[3,49],[3,50],[2,50],[2,49]],'
          '[[2.1,49.1],[2.1,49.9],[2.9,49.9],[2.9,49.1],[2.1,49.1]]] } },'
          '{ "type": "Feature", "geometry": { "type": "Polygon",'
          ' "coordinates": [[[2,49],[2,50],[3,50],[3,49],[2,49]],'
          '[[2.1,49.1],[2.9,49.1],[2.9,49.9],[2.1,49.9],[2.1,49.1]]] } }'
          ']}',
          format='GeoJSON',
          layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(winding_path, max_size=10000)
      ring_outer = [
          [2.0, 49.0],
          [3.0, 49.0],
          [3.0, 50.0],
          [2.0, 50.0],
          [2.0, 49.0],
      ]
      ring_inner = [
          [2.1, 49.1],
          [2.1, 49.9],
          [2.9, 49.9],
          [2.9, 49.1],
          [2.1, 49.1],
      ]
      expected_winding = {
          'type': 'FeatureCollection',
          'bbox': [2.0, 49.0, 3.0, 50.0],
          'features': [
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [2.0, 49.0, 3.0, 50.0],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [ring_outer, ring_inner],
                  },
              },
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [2.0, 49.0, 3.0, 50.0],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [ring_outer, ring_inner],
                  },
              },
          ],
      }
      self.assertEqual(json.loads(got), expected_winding)

      # Test foreign member filtering under RFC7946.
      foreign_path = f'{tmpdir}/foreign.json'
      with gdal.OpenEx(
          '{\n'
          '"type": "FeatureCollection",\n'
          '"coordinates": "should not be found in output",\n'
          '"geometries": "should not be found in output",\n'
          '"geometry": "should not be found in output",\n'
          '"properties": "should not be found in output",\n'
          '"valid": "should be in output",\n'
          '"crs": "should not be found in output",\n'
          '"bbox": [0,0,0,0],\n'
          '"features": [\n'
          '{ "type": "Feature",\n'
          '  "id": ["not expected as child of features"],\n'
          '  "coordinates": "should not be found in output",\n'
          '  "geometries": "should not be found in output",\n'
          '  "features": "should not be found in output",\n'
          '  "valid": "should be in output",\n'
          '  "properties": { "foo": "bar" },\n'
          '  "geometry": {\n'
          '    "type": "Point",\n'
          '    "bbox": [0,0,0,0],\n'
          '    "geometry": "should not be found in output",\n'
          '    "properties": "should not be found in output",\n'
          '    "features": "should not be found in output",\n'
          '    "valid": "should be in output",\n'
          '    "coordinates": [2,49]\n'
          '  }\n'
          '}\n'
          ']\n'
          '}\n',
          gdal.OF_VECTOR | gdal.OF_READONLY,
          open_options=['NATIVE_DATA=YES'],
      ) as src_ds:
        with gdal.VectorTranslate(
            foreign_path,
            src_ds,
            format='GeoJSON',
            layerCreationOptions=['RFC7946=YES'],
        ) as _:
          pass
      got = gcore_util.vsi_read_file_as_string(foreign_path, max_size=10000)
      expected_foreign = {
          'type': 'FeatureCollection',
          'valid': 'should be in output',
          'bbox': [2.0, 49.0, 2.0, 49.0],
          'features': [{
              'type': 'Feature',
              'valid': 'should be in output',
              'properties': {
                  'id': ['not expected as child of features'],
                  'foo': 'bar',
              },
              'geometry': {
                  'type': 'Point',
                  'coordinates': [2.0, 49.0],
                  'valid': 'should be in output',
              },
          }],
      }
      self.assertEqual(json.loads(got), expected_foreign)

  def test_rfc7946_antimeridian_wrapping(self) -> None:
    # Upstream: test_ogr_geojson_56
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_56/') as tmpdir:
      # Offsetting longitudes beyond antimeridian.
      offset_path = f'{tmpdir}/offset.json'
      with gdal.VectorTranslate(
          offset_path,
          '{"type": "FeatureCollection", "features": ['
          '{ "type": "Feature", "geometry":'
          ' { "type": "Point", "coordinates": [182, 49] } },'
          '{ "type": "Feature", "geometry":'
          ' { "type": "Point", "coordinates": [-183, 50] } },'
          '{ "type": "Feature", "geometry":'
          ' { "type": "LineString", "coordinates": [[-183, 51],[-182, 48]] } },'
          '{ "type": "Feature", "geometry":'
          ' { "type": "LineString", "coordinates": [[182, 52],[183, 47]] } },'
          '{ "type": "Feature", "geometry":'
          ' { "type": "Polygon", "coordinates":'
          ' [[[-183, 51],[-183, 48],[-182, 48],[-183, 48],[-183, 51]]] } },'
          '{ "type": "Feature", "geometry":'
          ' { "type": "Polygon", "coordinates":'
          ' [[[183, 51],[183, 48],[182, 48],[183, 48],[183, 51]]] } }'
          ']}',
          format='GeoJSON',
          layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(offset_path, max_size=10000)
      expected1 = {
          'type': 'FeatureCollection',
          'bbox': [-178.0, 47.0, 178.0, 52.0],
          'features': [
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [-178.0, 49.0, -178.0, 49.0],
                  'geometry': {'type': 'Point', 'coordinates': [-178.0, 49.0]},
              },
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [177.0, 50.0, 177.0, 50.0],
                  'geometry': {'type': 'Point', 'coordinates': [177.0, 50.0]},
              },
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [177.0, 48.0, 178.0, 51.0],
                  'geometry': {
                      'type': 'LineString',
                      'coordinates': [[177.0, 51.0], [178.0, 48.0]],
                  },
              },
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [-178.0, 47.0, -177.0, 52.0],
                  'geometry': {
                      'type': 'LineString',
                      'coordinates': [[-178.0, 52.0], [-177.0, 47.0]],
                  },
              },
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [177.0, 48.0, 178.0, 51.0],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [[
                          [177.0, 51.0],
                          [177.0, 48.0],
                          [178.0, 48.0],
                          [177.0, 48.0],
                          [177.0, 51.0],
                      ]],
                  },
              },
              {
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [-178.0, 48.0, -177.0, 51.0],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [[
                          [-177.0, 51.0],
                          [-177.0, 48.0],
                          [-178.0, 48.0],
                          [-177.0, 48.0],
                          [-177.0, 51.0],
                      ]],
                  },
              },
          ],
      }
      self.assertEqual(json.loads(got), expected1)

      # Geometries across the antimeridian.
      crossing_path = f'{tmpdir}/crossing.json'
      with gdal.VectorTranslate(
          crossing_path,
          '{"type": "FeatureCollection", "features": [{ "type": "Feature",'
          ' "geometry": { "type": "LineString", "coordinates": [[179,'
          ' 51],[-179, 48]] } },{ "type": "Feature", "geometry": { "type":'
          ' "LineString", "coordinates": [[-179, 52],[179, 47]] } },{ "type":'
          ' "Feature", "geometry": { "type": "MultiLineString", "coordinates":'
          ' [ [ [ 179.0, 51.0 ], [ 180.0, 49.5 ] ], [ [ -180.0, 49.5 ], ['
          ' -179.0, 48.0 ] ] ] } },{ "type": "Feature", "geometry": { "type":'
          ' "Polygon", "coordinates": [[[177, 51],[-175, 51],[-175, 48],[177,'
          ' 48],[177, 51]]] } },{ "type": "Feature", "geometry": { "type":'
          ' "MultiPolygon", "coordinates": [ [ [ [ 177.0, 51.0 ], [ 177.0, 48.0'
          ' ], [ 180.0, 48.0 ], [ 180.0, 51.0 ], [ 177.0, 51.0 ] ] ], [ [ ['
          ' -180.0, 51.0 ], [ -180.0, 48.0 ], [ -175.0, 48.0 ], [ -175.0, 51.0'
          ' ], [ -180.0, 51.0 ] ] ] ] } },{ "type": "Feature", "geometry": {'
          ' "type": "MultiPolygon", "coordinates": [ [ [ [ 172, 52 ], [ 173, 52'
          ' ], [ 173, 51 ], [ 172, 51 ], [ 172, 52 ] ] ], [ [ [ -162, 52 ], ['
          ' -163, 52 ], [ -163, 51 ], [ -162, 51 ], [ -162, 52 ] ] ] ] } }]}',
          format='GeoJSON',
          layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(crossing_path, max_size=10000)
      j_got = json.loads(got)
      self.assertEqual(j_got['bbox'], [172.0, 47.0, -162.0, 52.0])
      expected_features = [
          (
              [179.0, 48.0, -179.0, 51.0],
              {
                  'type': 'MultiLineString',
                  'coordinates': [
                      [[179.0, 51.0], [180.0, 49.5]],
                      [[-180.0, 49.5], [-179.0, 48.0]],
                  ],
              },
          ),
          (
              [179.0, 47.0, -179.0, 52.0],
              {
                  'type': 'MultiLineString',
                  'coordinates': [
                      [[-179.0, 52.0], [-180.0, 49.5]],
                      [[180.0, 49.5], [179.0, 47.0]],
                  ],
              },
          ),
          (
              [179.0, 48.0, -179.0, 51.0],
              {
                  'type': 'MultiLineString',
                  'coordinates': [
                      [[179.0, 51.0], [180.0, 49.5]],
                      [[-180.0, 49.5], [-179.0, 48.0]],
                  ],
              },
          ),
          (
              [177.0, 48.0, -175.0, 51.0],
              {
                  'type': 'MultiPolygon',
                  'coordinates': [
                      [[
                          [177.0, 51.0],
                          [177.0, 48.0],
                          [180.0, 48.0],
                          [180.0, 51.0],
                          [177.0, 51.0],
                      ]],
                      [[
                          [-180.0, 51.0],
                          [-180.0, 48.0],
                          [-175.0, 48.0],
                          [-175.0, 51.0],
                          [-180.0, 51.0],
                      ]],
                  ],
              },
          ),
          (
              [177.0, 48.0, -175.0, 51.0],
              {
                  'type': 'MultiPolygon',
                  'coordinates': [
                      [[
                          [177.0, 51.0],
                          [177.0, 48.0],
                          [180.0, 48.0],
                          [180.0, 51.0],
                          [177.0, 51.0],
                      ]],
                      [[
                          [-180.0, 51.0],
                          [-180.0, 48.0],
                          [-175.0, 48.0],
                          [-175.0, 51.0],
                          [-180.0, 51.0],
                      ]],
                  ],
              },
          ),
          (
              [172, 51, -162, 52],
              {
                  'type': 'MultiPolygon',
                  'coordinates': [
                      [[[172, 52], [173, 52], [173, 51], [172, 51], [172, 52]]],
                      [[
                          [-162, 52],
                          [-163, 52],
                          [-163, 51],
                          [-162, 51],
                          [-162, 52],
                      ]],
                  ],
              },
          ),
      ]
      for i, (exp_bbox, exp_geom) in enumerate(expected_features):
        with self.subTest(crossing_feature=i):
          self.assertEqual(j_got['features'][i]['bbox'], exp_bbox)
          self._check_topo_geometry(
              ogr.CreateGeometryFromJson(
                  json.dumps(j_got['features'][i]['geometry'])
              ),
              ogr.CreateGeometryFromJson(json.dumps(exp_geom)),
          )

      # Geometries that defeat antimeridian heuristics.
      mp_geoms = [
          [
              [[[172, 52], [173, 52], [173, 51], [172, 51], [172, 52]]],
              [[[-162, 52], [-163, 52], [-163, 51], [-162, 51], [-162, 52]]],
              [[[-80, 10], [-60, 10], [-60, 11], [-80, 10]]],
          ],
          [
              [[[172, 52], [173, 52], [173, 51], [172, 51], [172, 52]]],
              [[[-162, 52], [-163, 52], [-163, 51], [-162, 51], [-162, 52]]],
              [[[80, 10], [60, 10], [60, 11], [80, 10]]],
          ],
          [
              [[[172, 52], [173, 52], [173, 51], [172, 51], [172, 52]]],
              [[[-162, 52], [-163, 52], [-163, 51], [-162, 51], [-162, 52]]],
              [[[10, 10], [120, 10], [120, 11], [10, 10]]],
          ],
          [
              [[[172, 52], [173, 52], [173, 51], [172, 51], [172, 52]]],
              [[[-162, 52], [-163, 52], [-163, 51], [-162, 51], [-162, 52]]],
              [[[-91, 10], [-80, 10], [-80, 11], [-91, 10]]],
          ],
      ]
      src_fc = {
          'type': 'FeatureCollection',
          'features': [
              {
                  'type': 'Feature',
                  'geometry': {'type': 'MultiPolygon', 'coordinates': coords},
              }
              for coords in mp_geoms
          ],
      }
      heuristic_path = f'{tmpdir}/heuristic_defeat.json'
      with gdal.VectorTranslate(
          heuristic_path,
          json.dumps(src_fc),
          format='GeoJSON',
          layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(heuristic_path, max_size=10000)
      j_got = json.loads(got)
      self.assertEqual(j_got['bbox'], [-163.0, 10.0, 173.0, 52.0])
      for i, coords in enumerate(mp_geoms):
        with self.subTest(heuristic_feature=i):
          self.assertEqual(
              j_got['features'][i]['bbox'], [-163.0, 10.0, 173.0, 52.0]
          )
          self._check_topo_geometry(
              ogr.CreateGeometryFromJson(
                  json.dumps(j_got['features'][i]['geometry'])
              ),
              ogr.CreateGeometryFromJson(
                  json.dumps({'type': 'MultiPolygon', 'coordinates': coords})
              ),
          )

  def test_rfc7946_world_extent_polygon(self) -> None:
    # Upstream: test_ogr_geojson_56_world
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_56_world/') as tmpdir:
      out_path = f'{tmpdir}/out.json'
      with gdal.VectorTranslate(
          out_path,
          '{"type": "FeatureCollection", "features": ['
          '{ "type": "Feature", "geometry": {"type":"Polygon","coordinates":'
          '[[[-180,-90.0],[180,-90.0],[180,90.0],[-180,90.0],[-180,-90.0]]]} }'
          ']}',
          format='GeoJSON',
          layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(out_path, max_size=10000)
      expected = {
          'type': 'FeatureCollection',
          'bbox': [-180.0, -90.0, 180.0, 90.0],
          'features': [{
              'type': 'Feature',
              'properties': {},
              'bbox': [-180.0, -90.0, 180.0, 90.0],
              'geometry': {
                  'type': 'Polygon',
                  'coordinates': [[
                      [-180.0, -90.0],
                      [180.0, -90.0],
                      [180.0, 90.0],
                      [-180.0, 90.0],
                      [-180.0, -90.0],
                  ]],
              },
          }],
      }
      self.assertEqual(json.loads(got), expected)

  def test_rfc7946_antimeridian_edge_cases(self) -> None:
    # Upstream: test_ogr_geojson_56_next
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_56_next/') as tmpdir:
      poly_path = f'{tmpdir}/polygon.json'
      with gdal.VectorTranslate(
          poly_path,
          '{"type": "FeatureCollection", "features": ['
          '{ "type": "Feature", "geometry": {"type":"Polygon","coordinates":'
          '[[[-180,50],[179.5,50.0],[179.5,40],[-180,45],[-180,50]]]} }'
          ']}',
          format='GeoJSON',
          layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
      ) as _:
        pass
      got = json.loads(
          gcore_util.vsi_read_file_as_string(poly_path, max_size=10000)
      )
      expected1 = {
          'type': 'FeatureCollection',
          'bbox': [179.5, 40.0, 180.0, 50.0],
          'features': [{
              'type': 'Feature',
              'properties': {},
              'bbox': [179.5, 40.0, 180.0, 50.0],
              'geometry': {
                  'type': 'Polygon',
                  'coordinates': [[
                      [179.5, 40.0],
                      [180.0, 45.0],
                      [180.0, 50.0],
                      [179.5, 50.0],
                      [179.5, 40.0],
                  ]],
              },
          }],
      }
      expected2 = {
          'type': 'FeatureCollection',
          'bbox': [179.5, 40.0, 180.0, 50.0],
          'features': [{
              'type': 'Feature',
              'properties': {},
              'bbox': [179.5, 40.0, 180.0, 50.0],
              'geometry': {
                  'type': 'Polygon',
                  'coordinates': [[
                      [180.0, 45.0],
                      [180.0, 50.0],
                      [179.5, 50.0],
                      [179.5, 40.0],
                      [180.0, 45.0],
                  ]],
              },
          }],
      }
      self.assertIn(got, (expected1, expected2))

      # WRAPDATELINE=NO
      nowrap_path = f'{tmpdir}/nowrap.json'
      with gdal.VectorTranslate(
          nowrap_path,
          '{"type":"LineString","coordinates":[[179,50],[-179,50]]}',
          format='GeoJSON',
          layerCreationOptions=[
              'RFC7946=YES',
              'WRITE_BBOX=YES',
              'WRAPDATELINE=NO',
          ],
      ) as _:
        pass
      got = json.loads(
          gcore_util.vsi_read_file_as_string(nowrap_path, max_size=10000)
      )
      self.assertEqual(
          got,
          {
              'type': 'FeatureCollection',
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [-179.0, 50.0, 179.0, 50.0],
                  'geometry': {
                      'type': 'LineString',
                      'coordinates': [[179.0, 50.0], [-179.0, 50.0]],
                  },
              }],
              'bbox': [-179.0, 50.0, 179.0, 50.0],
          },
      )

      # Line geometry with one longitude at +/- 180deg (#8645)
      for idx, (coords, exp_ml) in enumerate([
          (
              [[-179, 0], [-180, 0], [179, 0]],
              [[[-179.0, 0.0], [-180.0, 0.0]], [[180.0, 0.0], [179.0, 0.0]]],
          ),
          (
              [[179, 0], [180, 0], [-179, 0]],
              [[[179.0, 0.0], [180.0, 0.0]], [[-180.0, 0.0], [-179.0, 0.0]]],
          ),
      ]):
        with self.subTest(line_180_case=idx):
          line_path = f'{tmpdir}/line_180_{idx}.json'
          with gdal.VectorTranslate(
              line_path,
              json.dumps({
                  'type': 'FeatureCollection',
                  'features': [{
                      'type': 'Feature',
                      'geometry': {'type': 'LineString', 'coordinates': coords},
                  }],
              }),
              format='GeoJSON',
              layerCreationOptions=['RFC7946=YES', 'WRITE_BBOX=YES'],
          ) as _:
            pass
          got = json.loads(
              gcore_util.vsi_read_file_as_string(line_path, max_size=10000)
          )
          self.assertEqual(
              got,
              {
                  'type': 'FeatureCollection',
                  'bbox': [179.0, 0.0, -179.0, 0.0],
                  'features': [{
                      'type': 'Feature',
                      'properties': {},
                      'bbox': [179.0, 0.0, -179.0, 0.0],
                      'geometry': {
                          'type': 'MultiLineString',
                          'coordinates': exp_ml,
                      },
                  }],
              },
          )

  def _mem_ds_from_wkts(
      self, proj4_or_wkt: str, wkts: list[str]
  ) -> gdal.Dataset:
    src_ds = gdal.GetDriverByName('MEM').Create('', 0, 0, 0)
    sr = osr.SpatialReference()
    sr.SetFromUserInput(proj4_or_wkt)
    lyr = src_ds.CreateLayer('test', srs=sr)
    for wkt in wkts:
      f = ogr.Feature(lyr.GetLayerDefn())
      f.SetGeometry(ogr.CreateGeometryFromWkt(wkt))
      lyr.CreateFeature(f)
    return src_ds

  def test_rfc7946_reprojection_and_antimeridian_wrapping(self) -> None:
    # Upstream: test_ogr_geojson_57
    eqc_proj = (
        '+proj=eqc +lat_ts=0 +lat_0=0 +lon_0=0 +x_0=0 +y_0=0 '
        '+datum=WGS84 +units=m +no_defs'
    )
    north_polar_proj = (
        '+proj=stere +lat_0=90 +lat_ts=71 +lon_0=0 +k=1 +x_0=0 +y_0=0 '
        '+datum=WGS84 +units=m +no_defs'
    )
    south_polar_proj = (
        '+proj=stere +lat_0=-90 +lat_ts=-71 +lon_0=0 +k=1 +x_0=0 +y_0=0 '
        '+datum=WGS84 +units=m +no_defs'
    )
    utm60_proj = '+proj=utm +zone=60 +datum=WGS84 +units=m +no_defs'

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_57/') as tmpdir:

      def _translate_and_read(
          proj4_or_wkt: str, wkts: list[str], name: str
      ) -> dict[str, Any]:
        out_path = f'{tmpdir}/{name}.json'
        with self._mem_ds_from_wkts(proj4_or_wkt, wkts) as src_ds:
          with gdal.VectorTranslate(
              out_path,
              src_ds,
              format='GeoJSON',
              layerCreationOptions=[
                  'WRITE_NAME=NO',
                  'RFC7946=YES',
                  'WRITE_BBOX=YES',
              ],
          ) as _:
            pass
        got = gcore_util.vsi_read_file_as_string(out_path, max_size=20000)
        parsed = json.loads(got)
        self.assertNotIn('name', parsed)
        return parsed

      # Standard case: WGS 84 / Plate Carree.
      # Modern PROJ implements ellipsoidal EQC (lat +/-18.0814781 for WGS84);
      # older PROJ used spherical EQC (lat +/-17.9663057).
      self.assertEqual(
          _translate_and_read(
              eqc_proj,
              [
                  'POLYGON((2000000 2000000,2000000 -2000000,-2000000'
                  ' -2000000,-2000000 2000000,2000000 2000000))'
              ],
              'eqc',
          ),
          {
              'type': 'FeatureCollection',
              'bbox': [-17.9663057, -18.0814781, 17.9663057, 18.0814781],
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [-17.9663057, -18.0814781, 17.9663057, 18.0814781],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [[
                          [17.9663057, 18.0814781],
                          [-17.9663057, 18.0814781],
                          [-17.9663057, -18.0814781],
                          [17.9663057, -18.0814781],
                          [17.9663057, 18.0814781],
                      ]],
                  },
              }],
          },
      )

      # Arctic Polar Stereographic.
      got = _translate_and_read(
          north_polar_proj,
          [
              (
                  'POLYGON((2000000 2000000,2000000 -2000000,-2000000 -2000000,'
                  '-2000000 2000000,2000000 2000000))'
              ),
              (
                  'POLYGON((-2000000 -2000000,-1000000 -2000000,-1000000'
                  ' 2000000,-2000000 2000000,-2000000 -2000000))'
              ),
          ],
          'north_polar',
      )
      self.assertEqual(got['bbox'], [-180.0, 64.3861643, 180.0, 90.0])
      self._check_topo_geometry(
          ogr.CreateGeometryFromJson(
              json.dumps(got['features'][0]['geometry'])
          ),
          ogr.CreateGeometryFromJson(
              json.dumps({
                  'type': 'Polygon',
                  'coordinates': [[
                      [135.0, 64.3861643],
                      [180.0, 71.7425119],
                      [180.0, 90.0],
                      [-180.0, 90.0],
                      [-180.0, 71.7425119],
                      [-135.0, 64.3861643],
                      [-45.0, 64.3861643],
                      [45.0, 64.3861643],
                      [135.0, 64.3861643],
                  ]],
              })
          ),
      )
      self._check_topo_geometry(
          ogr.CreateGeometryFromJson(
              json.dumps(got['features'][1]['geometry'])
          ),
          ogr.CreateGeometryFromJson(
              json.dumps({
                  'type': 'Polygon',
                  'coordinates': [[
                      [-45.0, 64.3861643],
                      [-26.5650512, 69.6286694],
                      [-153.4349488, 69.6286694],
                      [-135.0, 64.3861643],
                      [-45.0, 64.3861643],
                  ]],
              })
          ),
      )

      # Slice of spherical cap (west hemisphere).
      self.assertEqual(
          _translate_and_read(
              north_polar_proj,
              [
                  'POLYGON((-2000000 2000000,0 0,-2000000 -2000000,-2000000'
                  ' 2000000))'
              ],
              'cap_west',
          ),
          {
              'type': 'FeatureCollection',
              'bbox': [-135.0, 64.3861643, -45.0, 90.0],
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [-135.0, 64.3861643, -45.0, 90.0],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [[
                          [-135.0, 64.3861643],
                          [-45.0, 64.3861643],
                          [-45.0, 90.0],
                          [-135.0, 90.0],
                          [-135.0, 64.3861643],
                      ]],
                  },
              }],
          },
      )

      # Slice of spherical cap (east hemisphere).
      self.assertEqual(
          _translate_and_read(
              north_polar_proj,
              [
                  'MULTIPOLYGON(((2000000 2000000,0 0,2000000 -2000000,2000000'
                  ' 2000000)))'
              ],
              'cap_east',
          ),
          {
              'type': 'FeatureCollection',
              'bbox': [45.0, 64.3861643, 135.0, 90.0],
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [45.0, 64.3861643, 135.0, 90.0],
                  'geometry': {
                      'type': 'MultiPolygon',
                      'coordinates': [[[
                          [135.0, 64.3861643],
                          [135.0, 90.0],
                          [45.0, 90.0],
                          [45.0, 64.3861643],
                          [135.0, 64.3861643],
                      ]]],
                  },
              }],
          },
      )

      # Slice of spherical cap crossing the antimeridian.
      got = _translate_and_read(
          north_polar_proj,
          ['POLYGON((100000 100000,-100000 100000,0 0,100000 100000))'],
          'cap_antimeridian',
      )
      exp_cap_variants = [
          {
              'type': 'FeatureCollection',
              'bbox': [135.0, 88.6984598, -135.0, 90.0],
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [135.0, 88.6984598, -135.0, 90.0],
                  'geometry': {
                      'type': 'MultiPolygon',
                      'coordinates': [
                          [[
                              [-135.0, 88.6984598],
                              [-180.0, 90.0],
                              [-180.0, 89.0796531],
                              [-135.0, 88.6984598],
                          ]],
                          [[
                              [180.0, 90.0],
                              [135.0, 88.6984598],
                              [180.0, 89.0796531],
                              [180.0, 90.0],
                          ]],
                      ],
                  },
              }],
          },
          {
              'type': 'FeatureCollection',
              'bbox': [135.0, 88.6984598, -135.0, 90.0],
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [135.0, 88.6984598, -135.0, 90.0],
                  'geometry': {
                      'type': 'MultiPolygon',
                      'coordinates': [
                          [[
                              [135.0, 88.6984598],
                              [180.0, 89.0796531],
                              [180.0, 90.0],
                              [135.0, 88.6984598],
                          ]],
                          [[
                              [-135.0, 88.6984598],
                              [-180.0, 90.0],
                              [-180.0, 89.0796531],
                              [-135.0, 88.6984598],
                          ]],
                      ],
                  },
              }],
          },
      ]
      self.assertIn(got, exp_cap_variants)

      # Antarctic Polar Stereographic.
      got = _translate_and_read(
          south_polar_proj,
          [
              'MULTIPOLYGON(((2000000 2000000,2000000 -2000000,'
              '-2000000 -2000000,-2000000 2000000,2000000 2000000)))'
          ],
          'south_polar',
      )
      self.assertEqual(got['bbox'], [-180.0, -90.0, 180.0, -64.3861643])
      self._check_topo_geometry(
          ogr.CreateGeometryFromJson(
              json.dumps(got['features'][0]['geometry'])
          ),
          ogr.CreateGeometryFromJson(
              json.dumps({
                  'type': 'Polygon',
                  'coordinates': [[
                      [45.0, -64.3861643],
                      [-45.0, -64.3861643],
                      [-135.0, -64.3861643],
                      [-180.0, -71.7425119],
                      [-180.0, -90.0],
                      [180.0, -90.0],
                      [180.0, -71.7425119],
                      [135.0, -64.3861643],
                      [45.0, -64.3861643],
                  ]],
              })
          ),
      )

      # UTM zone 60N crossing antimeridian.
      got = _translate_and_read(
          utm60_proj,
          [
              (
                  'POLYGON((670000 4000000,850000 4000000,850000 4100000,'
                  '670000 4100000,670000 4000000))'
              ),
              'MULTILINESTRING((670000 4000000,850000 4100000))',
              'LINESTRING(670000 0,850000 0)',
          ],
          'utm60_crossing',
      )
      self.assertEqual(
          got['bbox'], [178.5275649, 0.0, -179.0681936, 37.0308258]
      )
      expected_utm_geoms = [
          {
              'type': 'MultiPolygon',
              'coordinates': [
                  [[
                      [180.0, 36.1071354],
                      [180.0, 36.1071354],
                      [180.0, 37.0082839],
                      [180.0, 37.0082839],
                      [178.9112998, 37.0308258],
                      [178.8892102, 36.1298163],
                      [180.0, 36.1071354],
                  ]],
                  [[
                      [-180.0, 37.0082839],
                      [-180.0, 36.1071354],
                      [-180.0, 36.1071354],
                      [-179.1135277, 36.0816324],
                      [-179.0681936, 36.9810434],
                      [-180.0, 37.0082839],
                  ]],
              ],
          },
          {
              'type': 'MultiLineString',
              'coordinates': [
                  [[178.8892102, 36.1298163], [180.0, 36.5995612]],
                  [[-180.0, 36.5995612], [-179.0681936, 36.9810434]],
              ],
          },
          {
              'type': 'MultiLineString',
              'coordinates': [
                  [[178.5275649, 0.0], [180.0, 0.0]],
                  [[-180.0, 0.0], [-179.8562277, 0.0]],
              ],
          },
      ]
      for i, exp_geom in enumerate(expected_utm_geoms):
        with self.subTest(utm_feature=i):
          self._check_topo_geometry(
              ogr.CreateGeometryFromJson(
                  json.dumps(got['features'][i]['geometry'])
              ),
              ogr.CreateGeometryFromJson(json.dumps(exp_geom)),
          )

      # Polygon on west of antimeridian in UTM zone 60N.
      self.assertEqual(
          _translate_and_read(
              utm60_proj,
              [
                  'POLYGON((670000 4000000,700000 4000000,700000 4100000,'
                  '670000 4100000,670000 4000000))'
              ],
              'utm60_west',
          ),
          {
              'type': 'FeatureCollection',
              'bbox': [178.8892102, 36.1240958, 179.2483693, 37.0308258],
              'features': [{
                  'type': 'Feature',
                  'properties': {},
                  'bbox': [178.8892102, 36.1240958, 179.2483693, 37.0308258],
                  'geometry': {
                      'type': 'Polygon',
                      'coordinates': [[
                          [178.8892102, 36.1298163],
                          [179.2223914, 36.1240958],
                          [179.2483693, 37.0249155],
                          [178.9112998, 37.0308258],
                          [178.8892102, 36.1298163],
                      ]],
                  },
              }],
          },
      )

  def test_layer_name_round_trip(self) -> None:
    # Upstream: test_ogr_geojson_58
    with gdal.OpenEx(
        '{ "type": "FeatureCollection", "name": "layer_name", "features": []}',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayerByName('layer_name')
      self.assertIsNotNone(lyr)
      self.assertEqual(lyr.GetName(), 'layer_name')

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_58/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_58.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as ds:
        ds.CreateLayer('foo')
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayerByName('foo')
        self.assertIsNotNone(lyr)
        self.assertEqual(lyr.GetName(), 'foo')

  def test_empty_layer_name_defaults_to_ogrgeojson(self) -> None:
    # Upstream: test_ogr_geojson_empty_name
    with gdal.OpenEx(
        '{ "type": "FeatureCollection", "name": "", "features": []}',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      self.assertEqual(ds.GetLayer(0).GetName(), 'OGRGeoJSON')

  def test_layer_description_metadata(self) -> None:
    # Upstream: test_ogr_geojson_59
    with gdal.OpenEx(
        '{ "type": "FeatureCollection", "description": "my_description",'
        ' "features": []}',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      self.assertEqual(
          ds.GetLayer(0).GetMetadataItem('DESCRIPTION'), 'my_description'
      )

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_59/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_59.json'
      with self.driver.Create(filepath, 0, 0, 0, gdal.GDT_Unknown) as ds:
        ds.CreateLayer('foo', options=['DESCRIPTION=my desc'])
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayerByName('foo')
        self.assertEqual(lyr.GetMetadataItem('DESCRIPTION'), 'my desc')

  def test_null_and_unset_property_round_trip(self) -> None:
    # Upstream: test_ogr_geojson_60
    with gdal.OpenEx(
        '{ "type": "FeatureCollection", "features": [\n'
        '{ "type": "Feature", "properties" : { "foo" : "bar" } },\n'
        '{ "type": "Feature", "properties" : { "foo": null } },\n'
        '{ "type": "Feature", "properties" : {  } } ] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetNextFeature()['foo'], 'bar')
      self.assertTrue(lyr.GetNextFeature().IsFieldNull('foo'))
      self.assertFalse(lyr.GetNextFeature().IsFieldSet('foo'))

      with gcore_util.VsimemCleanupDir('/vsimem/geojson_60/') as tmpdir:
        out_path = f'{tmpdir}/ogr_geojson_60.json'
        with gdal.VectorTranslate(out_path, ds, format='GeoJSON') as _:
          pass
        data = gcore_util.vsi_read_file_as_string(out_path, max_size=10000)
        self.assertIn('"properties": { "foo": "bar" }', data)
        self.assertIn('"properties": { "foo": null }', data)
        self.assertIn('"properties": { }', data)

  def test_invalid_json_and_empty_property_name(self) -> None:
    # Upstream: test_ogr_geojson_61
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_61/') as tmpdir:
      filepath = f'{tmpdir}/ogr_geojson_61.json'
      gdal.FileFromMemBuffer(
          filepath, '{ "type": "FeatureCollection", "features": ['
      )
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'JSON parsing error|Failed to read GeoJSON data'
          ),
      ):
        gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY)

      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'JSON parsing error|Failed to read GeoJSON data'
          ),
      ):
        gdal.OpenEx(
            '{ "type": "Point", "x" : { "coordinates" : null } } ',
            gdal.OF_VECTOR | gdal.OF_READONLY,
        )

      gdal.FileFromMemBuffer(
          filepath,
          '{ "type": "FeatureCollection", "features": [ { "type": "Feature",'
          ' "properties": {"": 1}, "geometry": null }] }',
      )
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        f = ds.GetLayer(0).GetNextFeature()
        self.assertEqual(f.GetField(''), 1)

  def test_crs_parsing_valid_and_malformed(self) -> None:
    # Upstream: test_ogr_geojson_62
    bad_crs_jsons = (
        (
            '{ "type": "FeatureCollection", "crs": { "type":"name" },'
            ' "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"name",'
            ' "properties":null }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"name",'
            ' "properties":1 }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"name",'
            ' "properties":{"name":null} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"name",'
            ' "properties":{"name":1} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"name",'
            ' "properties":{"name":"x"} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG" },'
            ' "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG",'
            ' "properties":null }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG",'
            ' "properties":1 }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG",'
            ' "properties":{"code":null} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"link" },'
            ' "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"link",'
            ' "properties":null }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"link",'
            ' "properties":1 }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"link",'
            ' "properties":{"href":null} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC" },'
            ' "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC",'
            ' "properties":null }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC",'
            ' "properties":1 }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC",'
            ' "properties":{"urn":null} }, "features":[] }'
        ),
    )
    for i, bad_crs_json in enumerate(bad_crs_jsons):
      with self.subTest(bad_crs=i):
        with gdal.OpenEx(bad_crs_json, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
          self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
          lyr = ds.GetLayer(0)
          self.assertEqual(lyr.GetFeatureCount(), 0)
          self.assertEqual(lyr.GetSpatialRef().GetAuthorityCode(None), '4326')

    quiet_crs_jsons = (
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG",'
            ' "properties":{"code":1} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG",'
            ' "properties":{"code":"x"} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"link",'
            ' "properties":{"href":1} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"link",'
            ' "properties":{"href": "1"} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC",'
            ' "properties":{"urn":1} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC",'
            ' "properties":{"urn":"x"} }, "features":[] }'
        ),
    )
    for i, quiet_crs_json in enumerate(quiet_crs_jsons):
      with self.subTest(quiet_crs=i):
        with (
            gdal.quiet_errors(),
            gdal.OpenEx(
                quiet_crs_json, gdal.OF_VECTOR | gdal.OF_READONLY
            ) as ds,
        ):
          self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
          lyr = ds.GetLayer(0)
          self.assertEqual(lyr.GetFeatureCount(), 0)
          self.assertEqual(lyr.GetSpatialRef().GetAuthorityCode(None), '4326')

    with gdal.OpenEx(
        '{ "type": "FeatureCollection", "crs": { "type":"name", "properties":'
        '{"name": "urn:ogc:def:crs:EPSG::32631"} }, "features":[] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      srs = ds.GetLayer(0).GetSpatialRef()
      self.assertEqual(srs.GetAuthorityCode(None), '32631')
      self.assertEqual(srs.GetDataAxisToSRSAxisMapping(), [1, 2])

    with gdal.OpenEx(
        '{ "type": "FeatureCollection", "crs": { "type":"name", "properties":'
        '{"name": "urn:ogc:def:crs:OGC:1.3:CRS84"} }, "features":[] }',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      srs = ds.GetLayer(0).GetSpatialRef()
      self.assertEqual(srs.GetAuthorityCode(None), '4326')
      self.assertEqual(srs.GetDataAxisToSRSAxisMapping(), [2, 1])

    for i, crs_32631 in enumerate((
        (
            '{ "type": "FeatureCollection", "crs": { "type":"EPSG",'
            ' "properties":{"code": 32631} }, "features":[] }'
        ),
        (
            '{ "type": "FeatureCollection", "crs": { "type":"OGC",'
            ' "properties":{"urn": "urn:ogc:def:crs:EPSG::32631"} },'
            ' "features":[] }'
        ),
    )):
      with self.subTest(epsg_32631=i):
        with gdal.OpenEx(crs_32631, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
          srs = ds.GetLayer(0).GetSpatialRef()
          self.assertEqual(srs.GetAuthorityCode(None), '32631')

  def test_mixed_type_promotion_matches_reference(self) -> None:
    # Upstream: test_ogr_geojson_63
    ref_path = ogr_util.GetTestFilePath('geojson/test_type_promotion_ref.json')
    test_path = ogr_util.GetTestFilePath('geojson/test_type_promotion.json')
    promoted_to_json = frozenset({
        'bool_then_string',
        'bool_then_empty_array',
        'bool_then_obj',
        'int_then_string',
        'int_then_obj',
        'int64_then_string',
        'int64_then_obj',
        'real_then_string',
        'real_then_obj',
        'string_then_bool',
        'string_then_int',
        'string_then_int64',
        'string_then_real',
        'string_then_boollist',
        'string_then_intlist',
        'string_then_int64list',
        'string_then_reallist',
        'datetime_then_obj',
        'boollist_then_string',
        'boollist_then_obj',
        'intlist_then_string',
        'intlist_then_obj',
        'int64list_then_string',
        'int64list_then_obj',
        'reallist_then_string',
        'reallist_then_obj',
        'stringlist_then_obj',
        'obj',
        'mixed_array_str_int',
        'mixed_array_int_str',
        'mixed_array_int_array',
        'mixed_array_int_obj',
        'mixed_array_real_str',
        'mixed_array_int_bool',
        'mixed_array_bool_int',
        'mixed_array_int64_str',
    })
    with (
        gdal.OpenEx(ref_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds_ref,
        gdal.OpenEx(test_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
    ):
      self._compare_layers(
          ds.GetLayer(0),
          ds_ref.GetLayer(0),
          json_promoted_fields=promoted_to_json,
      )

  def test_drop_m_coordinate_on_json_export(self) -> None:
    # Upstream: test_ogr_geojson_64
    for in_wkt, exp_wkt in [
        ('POINT ZM(1 2 3 4)', 'POINT Z(1 2 3)'),
        ('POINT M(1 2 3)', 'POINT (1 2)'),
        ('LINESTRING ZM(1 2 3 4,5 6 7 8)', 'LINESTRING Z(1 2 3,5 6 7)'),
        ('LINESTRING M(1 2 3,4 5 6)', 'LINESTRING (1 2,4 5)'),
    ]:
      with self.subTest(wkt=in_wkt):
        g = ogr.CreateGeometryFromWkt(in_wkt)
        self.CheckFeatureGeometry(
            ogr.CreateGeometryFromJson(g.ExportToJson()),
            ogr.CreateGeometryFromWkt(exp_wkt),
        )

  def test_feature_crs_epsg_32631(self) -> None:
    # Upstream: test_ogr_geojson_65
    with gdal.OpenEx(
        '{\n'
        '"type": "FeatureCollection",\n'
        '"crs": { "type": "name", "properties":'
        ' { "name": "urn:ogc:def:crs:EPSG::32631" } },\n'
        '"features": [{\n'
        '"type": "Feature",\n'
        '"geometry": {"type": "Point", "coordinates": [500000,4500000]},\n'
        '"properties": {}}]}\n',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      f = ds.GetLayer(0).GetNextFeature()
      srs = f.GetGeometryRef().GetSpatialReference()
      self.assertEqual(int(srs.GetAuthorityCode('PROJCS')), 32631)

  def test_null_or_array_properties_ignored(self) -> None:
    # Upstream: test_ogr_geojson_66
    with gdal.OpenEx(
        '{\n'
        '"type": "FeatureCollection",\n'
        '"features": [\n'
        '{ "type": "Feature", "geometry": null, "properties": null },\n'
        '{ "type": "Feature", "geometry": null, "properties": [] }\n'
        ']}\n',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetFeatureCount(), 2)
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 0)

  def test_features_before_type_beyond_6000_bytes(self) -> None:
    # Upstream: test_ogr_geojson_67
    # Synthetic FeatureCollection >6000 bytes with "features" before "type".
    ring = [[round(i * 0.001, 3), 0.0] for i in range(600)]
    ring.extend([[0.6, 0.1], [0.0, 0.1], [0.0, 0.0]])
    payload = json.dumps(
        {
            'features': [{
                'geometry': {
                    'coordinates': [[ring]],
                    'type': 'MultiPolygon',
                },
                'id': 1,
                'type': 'Feature',
                'properties': {'name': 'Synthetic'},
            }],
            'type': 'FeatureCollection',
        },
        separators=(',', ':'),
    )
    self.assertGreater(payload.index('"type":"FeatureCollection"'), 6000)
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_67/') as tmpdir:
      filepath = f'{tmpdir}/features_before_type.geojson'
      gdal.FileFromMemBuffer(filepath, payload)
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        feat = lyr.GetNextFeature()
        self.assertEqual(feat.GetFID(), 1)
        self.assertEqual(feat['name'], 'Synthetic')
        self.assertTrue(feat.GetGeometryRef().IsValid())

  def test_id_field_and_id_type(self) -> None:
    # Upstream: test_ogr_geojson_id_field_and_id_type
    poly_path = ogr_util.GetTestFilePath('shape/poly/poly.shp')
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_id/') as tmpdir:
      id_str_path = f'{tmpdir}/id_str.json'
      with gdal.VectorTranslate(
          id_str_path,
          poly_path,
          options=(
              '-f GeoJSON -lco ID_TYPE=String -preserve_fid -limit 1 -fid 2'
          ),
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(id_str_path, max_size=10000)
      self.assertIn(
          '"id": "2", "properties": { "AREA": 261752.781, "EAS_ID": 171,'
          ' "PRFEDEA": "35043414" }',
          got,
      )

      id_int_path = f'{tmpdir}/id_int.json'
      with gdal.VectorTranslate(
          id_int_path,
          poly_path,
          options=(
              '-f GeoJSON -lco ID_TYPE=Integer -preserve_fid -limit 1 -fid 2'
          ),
      ) as _:
        pass
      got = gcore_util.vsi_read_file_as_string(id_int_path, max_size=10000)
      self.assertIn(
          '"id": 2, "properties": { "AREA": 261752.781, "EAS_ID": 171,'
          ' "PRFEDEA": "35043414" }',
          got,
      )

      for idx, (lco, expected_snippet) in enumerate([
          (
              ['ID_FIELD=EAS_ID'],
              (
                  '"id": 168, "properties": { "AREA": 215229.266,'
                  ' "PRFEDEA": "35043411" }'
              ),
          ),
          (
              ['ID_FIELD=EAS_ID', 'ID_TYPE=String'],
              (
                  '"id": "168", "properties": { "AREA": 215229.266,'
                  ' "PRFEDEA": "35043411" }'
              ),
          ),
      ]):
        out_path = f'{tmpdir}/lco_{idx}.json'
        with self.subTest(lco=lco):
          with gdal.VectorTranslate(
              out_path,
              poly_path,
              format='GeoJSON',
              layerCreationOptions=lco,
              limit=1,
          ) as _:
            pass
          got = gcore_util.vsi_read_file_as_string(out_path, max_size=10000)
          self.assertIn(expected_snippet, got)

          for re_idx, (reexport_lco, reexport_expected) in enumerate([
              ([], expected_snippet),
              (
                  ['ID_TYPE=String'],
                  (
                      '"id": "168", "properties": { "AREA": 215229.266,'
                      ' "PRFEDEA": "35043411" }'
                  ),
              ),
              (
                  ['ID_TYPE=Integer'],
                  (
                      '"id": 168, "properties": { "AREA": 215229.266,'
                      ' "PRFEDEA": "35043411" }'
                  ),
              ),
          ]):
            out2_path = f'{tmpdir}/reexport_{idx}_{re_idx}.json'
            with self.subTest(lco=lco, reexport_lco=reexport_lco):
              with gdal.OpenEx(
                  out_path,
                  gdal.OF_VECTOR | gdal.OF_READONLY,
                  open_options=['NATIVE_DATA=YES'],
              ) as src:
                with gdal.VectorTranslate(
                    out2_path,
                    src,
                    format='GeoJSON',
                    layerCreationOptions=reexport_lco,
                ) as _:
                  pass
              got2 = gcore_util.vsi_read_file_as_string(
                  out2_path, max_size=10000
              )
              self.assertIn(reexport_expected, got2)

      for idx, (lco, expected_snippet) in enumerate([
          (
              ['ID_FIELD=PRFEDEA'],
              (
                  '"id": "35043411", "properties": { "AREA": 215229.266,'
                  ' "EAS_ID": 168 }'
              ),
          ),
          (
              ['ID_FIELD=PRFEDEA', 'ID_TYPE=Integer'],
              (
                  '"id": 35043411, "properties": { "AREA": 215229.266,'
                  ' "EAS_ID": 168 }'
              ),
          ),
          (
              ['ID_GENERATE=YES'],
              (
                  '"id": 0, "properties": { "AREA": 215229.266, "EAS_ID": 168,'
                  ' "PRFEDEA": "35043411" }'
              ),
          ),
          (
              ['ID_GENERATE=YES', 'ID_TYPE=Integer'],
              (
                  '"id": 0, "properties": { "AREA": 215229.266, "EAS_ID": 168,'
                  ' "PRFEDEA": "35043411" }'
              ),
          ),
          (
              ['ID_GENERATE=YES', 'ID_TYPE=String'],
              (
                  '"id": "0", "properties": { "AREA": 215229.266, "EAS_ID":'
                  ' 168, "PRFEDEA": "35043411" }'
              ),
          ),
      ]):
        extra_path = f'{tmpdir}/extra_{idx}.json'
        with self.subTest(extra_lco=lco):
          with gdal.VectorTranslate(
              extra_path,
              poly_path,
              format='GeoJSON',
              layerCreationOptions=lco,
              limit=1,
          ) as _:
            pass
          got = gcore_util.vsi_read_file_as_string(extra_path, max_size=10000)
          self.assertIn(expected_snippet, got)

  def test_geometry_export_failures_and_nan(self) -> None:
    # Upstream: test_ogr_geojson_geom_export_failure
    g = ogr.CreateGeometryFromWkt('POINT EMPTY')
    self.assertIsNone(g.ExportToJson())

    g = ogr.CreateGeometryFromWkt('GEOMETRYCOLLECTION(TIN EMPTY)')
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(
            RuntimeError, r'unsupported as a GeoJSON geometry'
        ),
    ):
      g.ExportToJson()
    with ogr.ExceptionMgr(useExceptions=False), gdal.quiet_errors():
      self.assertEqual(
          json.loads(g.ExportToJson()),
          {'type': 'GeometryCollection', 'geometries': None},
      )

    g = ogr.Geometry(ogr.wkbLineString)
    g.AddPoint_2D(float('nan'), 0)
    gdal.ErrorReset()
    with gdal.quiet_errors():
      self.assertIsNone(g.ExportToJson())
    self.assertEqual(gdal.GetLastErrorType(), gdal.CE_Warning)

    g = ogr.Geometry(ogr.wkbPolygon)
    lr1 = ogr.Geometry(ogr.wkbLinearRing)
    for x, y in [(0, 0), (0, 1), (1, 1), (0, 0)]:
      lr1.AddPoint_2D(x, y)
    g.AddGeometry(lr1)
    lr2 = ogr.Geometry(ogr.wkbLinearRing)
    for x, y in [(0, 0), (float('nan'), 1), (1, 1), (0, 0)]:
      lr2.AddPoint_2D(x, y)
    g.AddGeometry(lr2)
    gdal.ErrorReset()
    with gdal.quiet_errors():
      self.assertIsNone(g.ExportToJson())
    self.assertEqual(gdal.GetLastErrorType(), gdal.CE_Warning)

  def test_crs_before_type_in_feature_collection(self) -> None:
    # Upstream: test_ogr_geojson_starting_with_crs
    with gdal.OpenEx(
        '{\n'
        '"crs": { "type": "name", "properties":'
        ' { "name": "urn:ogc:def:crs:EPSG::32631" } },\n'
        '"type": "FeatureCollection",\n'
        '"features": [{\n'
        '"type": "Feature",\n'
        '"geometry": {"type": "Point", "coordinates": [500000,4500000]},\n'
        '"properties": {}}]}\n',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetFeatureCount(), 1)
      self.assertEqual(lyr.GetSpatialRef().GetAuthorityCode(None), '32631')
      self.CheckFeatureGeometry(
          lyr.GetNextFeature(),
          ogr.CreateGeometryFromWkt('POINT (500000 4500000)'),
      )

  def test_append_flush_and_sync_to_disk(self) -> None:
    # Upstream: test_ogr_geojson_append_flush
    tmpfilename = (
        pathlib.Path(self.create_tempdir().full_path)
        / 'ogr_geojson_append_flush.json'
    )
    tmpfilename.write_text(
        '{\n'
        '"type": "FeatureCollection",\n'
        '"features": [\n'
        '{ "type": "Feature", "properties":'
        ' { "x": 1, "y": 2, "z": 3, "w": 4 },'
        ' "geometry": { "type": "Point", "coordinates": [ 0, 0 ] } } ] }',
        encoding='utf-8',
    )
    with gdal.OpenEx(str(tmpfilename), gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
      lyr = ds.GetLayer(0)
      f = ogr.Feature(lyr.GetLayerDefn())
      f['x'] = 10
      lyr.CreateFeature(f)
      self.assertEqual(lyr.SyncToDisk(), ogr.OGRERR_NONE)

      with gdal.OpenEx(
          str(tmpfilename), gdal.OF_VECTOR | gdal.OF_UPDATE
      ) as ds2:
        lyr2 = ds2.GetLayer(0)
        self.assertEqual(lyr2.GetFeatureCount(), 2)
        f1 = lyr2.GetNextFeature()
        self.assertEqual(f1['x'], 1)
        f2 = lyr2.GetNextFeature()
        self.assertIsNotNone(f2)
        self.assertEqual(f2['x'], 10)

  def test_empty_geometrycollection_from_json(self) -> None:
    # Upstream: test_ogr_geojson_empty_geometrycollection
    g = ogr.CreateGeometryFromJson(
        '{"type": "GeometryCollection", "geometries": []}'
    )
    self.assertEqual(g.ExportToWkt(), 'GEOMETRYCOLLECTION EMPTY')

  def test_read_fields_with_different_case(self) -> None:
    # Upstream: test_ogr_geojson_read_fields_with_different_case
    with gdal.OpenEx(
        '{\n'
        '"type": "FeatureCollection",\n'
        '"features": [\n'
        '{ "type": "Feature", "id": "my_id", "geometry": null, "properties":\n'
        '{ "ID": "MY_ID", "x": "foo", "X": "FOO"} }\n'
        ']}\n',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      f = ds.GetLayer(0).GetNextFeature()
      self.assertEqual(f.GetField(0), 'my_id')
      self.assertEqual(f.GetField(1), 'MY_ID')
      self.assertEqual(f.GetField(2), 'foo')
      self.assertEqual(f.GetField(3), 'FOO')

  def test_clip_geometries_rfc7946(self) -> None:
    # Upstream: test_ogr_geojson_clip_geometries_rfc7946
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_clip/') as tmpdir:
      out_path = f'{tmpdir}/out.json'
      with gdal.VectorTranslate(
          out_path,
          '{"type": "FeatureCollection", "features": ['
          '{ "type": "Feature", "geometry": {"type":"Polygon","coordinates":'
          '[[[-220,-20],[-220,30],[16,30],[16,-20],[-220,-20]]]} },'
          '{ "type": "Feature", "geometry": {"type":"Polygon","coordinates":'
          '[[[220,40],[220,70],[-16,70],[-16,40],[220,40]]]} },'
          '{ "type": "Feature", "geometry": {"type":"Polygon","coordinates":'
          '[[[170,-40],[170,-70],[-16,70],[-16,-40],[170,-40]]]} }'
          ']}',
          options='-f GeoJSON -lco RFC7946=YES',
      ) as _:
        pass
      expected_wkts = [
          (
              'MULTIPOLYGON (((-180 30,-180 -20,16 -20,16 30,-180 30)),'
              '((140 -20,180 -20,180 30,140 30,140 -20)))'
          ),
          (
              'MULTIPOLYGON (((180 40,180 70,-16 70,-16 40,180 40)),'
              '((-180 70,-180 40,-140 40,-140 70,-180 70)))'
          ),
          'POLYGON ((170 -40,-16 -40,-16 70,170 -70,170 -40))',
      ]
      with gdal.OpenEx(out_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        for idx, exp_wkt in enumerate(expected_wkts):
          with self.subTest(feature=idx):
            self._check_topo_geometry(
                lyr.GetNextFeature(), ogr.CreateGeometryFromWkt(exp_wkt)
            )

  def test_non_finite_property_values(self) -> None:
    # Upstream: test_ogr_geojson_non_finite
    json_content = (
        '{\n'
        '  "type": "FeatureCollection",\n'
        '  "features": [\n'
        '      { "type": "Feature", "properties": { "inf_prop": infinity,'
        ' "minus_inf_prop": -infinity, "nan_prop": nan },'
        ' "geometry": null }\n'
        '  ]\n'
        '}\n'
    )
    with (
        gdal.quiet_errors(),
        gdal.OpenEx(json_content, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
    ):
      lyr = ds.GetLayer(0)
      f = lyr.GetNextFeature()
      for i in range(3):
        self.assertEqual(
            lyr.GetLayerDefn().GetFieldDefn(i).GetType(), ogr.OFTReal
        )
      self.assertEqual(f['inf_prop'], float('inf'))
      self.assertEqual(f['minus_inf_prop'], float('-inf'))
      self.assertTrue(math.isnan(f['nan_prop']))

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_non_finite/') as tmpdir:
      default_path = f'{tmpdir}/default.json'
      with gdal.quiet_errors():
        with gdal.VectorTranslate(
            default_path, json_content, options='-f GeoJSON'
        ) as _:
          pass
      with gdal.OpenEx(default_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetLayer(0).GetLayerDefn().GetFieldCount(), 0)

      non_finite_path = f'{tmpdir}/non_finite.json'
      with gdal.quiet_errors():
        with gdal.VectorTranslate(
            non_finite_path,
            json_content,
            options='-f GeoJSON -lco WRITE_NON_FINITE_VALUES=YES',
        ) as _:
          pass
      with gdal.OpenEx(
          non_finite_path, gdal.OF_VECTOR | gdal.OF_READONLY
      ) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 3)
        f = lyr.GetNextFeature()
        self.assertEqual(f['inf_prop'], float('inf'))
        self.assertEqual(f['minus_inf_prop'], float('-inf'))
        self.assertTrue(math.isnan(f['nan_prop']))

  def test_json_string_autodetect_on_write(self) -> None:
    # Upstream: test_ogr_geojson_json_string_autodetect
    json_content = (
        '{\n'
        '  "type": "FeatureCollection",\n'
        '  "features": [\n'
        '      { "type": "Feature", "properties": { "jsonish": "[5]" },'
        ' "geometry": null }\n'
        '  ]\n'
        '}\n'
    )
    with (
        gdal.quiet_errors(),
        gdal.OpenEx(json_content, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
    ):
      lyr = ds.GetLayer(0)
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTString
      )
      self.assertEqual(lyr.GetNextFeature()['jsonish'], '[5]')

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_autodetect/') as tmpdir:
      on_path = f'{tmpdir}/autodetect_on.json'
      with gdal.quiet_errors():
        with gdal.VectorTranslate(
            on_path, json_content, options='-f GeoJSON'
        ) as _:
          pass
      with gdal.OpenEx(on_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 1)
        self.assertEqual(
            lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTIntegerList
        )

      off_path = f'{tmpdir}/autodetect_off.json'
      with gdal.quiet_errors():
        with gdal.VectorTranslate(
            off_path,
            json_content,
            options='-f GeoJSON -lco AUTODETECT_JSON_STRINGS=FALSE',
        ) as _:
          pass
      with gdal.OpenEx(off_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 1)
        self.assertEqual(
            lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTString
        )
        self.assertEqual(lyr.GetNextFeature()['jsonish'], '[5]')

  def test_random_reading_with_id(self) -> None:
    # Upstream: test_ogr_geojson_random_reading_with_id
    json_content = (
        '{\n'
        '  "type": "FeatureCollection",\n'
        '  "features": [\n'
        '      { "type": "Feature", "id": 1, "properties": { "a": "a" },'
        ' "geometry": null },\n'
        '      { "type": "Feature", "id": 2, "properties": { "a": "bc" },'
        ' "geometry": null }\n'
        '  ]\n'
        '}\n'
    )
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_rand_id/') as tmpdir:
      filename = f'{tmpdir}/temp.json'
      gdal.FileFromMemBuffer(filename, json_content)
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        f1_ref = lyr.GetNextFeature()
        f2_ref = lyr.GetNextFeature()
        self.assertTrue(lyr.GetFeature(1).Equal(f1_ref))
        self.assertTrue(lyr.GetFeature(2).Equal(f2_ref))
        self.assertIsNone(lyr.GetFeature(3))

  def test_random_reading_without_id(self) -> None:
    # Upstream: test_ogr_geojson_random_reading_without_id
    json_content = (
        '{\n'
        '  "type": "FeatureCollection",\n'
        '  "features": [\n'
        '      { "type": "Feature", "properties": { "a": "a" },'
        ' "geometry": null },\n'
        '      { "type": "Feature", "properties": { "a": "bc" },'
        ' "geometry": null }\n'
        '  ]\n'
        '}\n'
    )
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_rand_noid/') as tmpdir:
      filename = f'{tmpdir}/temp.json'
      gdal.FileFromMemBuffer(filename, json_content)
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        f1_ref = lyr.GetNextFeature()
        f2_ref = lyr.GetNextFeature()
        self.assertTrue(lyr.GetFeature(0).Equal(f1_ref))
        self.assertTrue(lyr.GetFeature(1).Equal(f2_ref))
        self.assertIsNone(lyr.GetFeature(2))

  def test_single_feature_random_reading_with_id(self) -> None:
    # Upstream: test_ogr_geojson_single_feature_random_reading_with_id
    json_content = (
        '{ "type": "Feature", "id": 1, "properties": { "a": "a" },'
        ' "geometry": null }\n'
    )
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_single_id/') as tmpdir:
      filename = f'{tmpdir}/temp.json'
      gdal.FileFromMemBuffer(filename, json_content)
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        f1_ref = lyr.GetNextFeature()
        self.assertTrue(lyr.GetFeature(1).Equal(f1_ref))

  @parameterized.named_parameters(
      {
          'testcase_name': 'both_3d',
          'coords1': '[1,2,3]',
          'coords2': '[1,2,4]',
      },
      {
          'testcase_name': 'first_3d',
          'coords1': '[1,2,3]',
          'coords2': '[1,2]',
      },
      {
          'testcase_name': 'second_3d',
          'coords1': '[1,2]',
          'coords2': '[1,2,4]',
      },
  )
  def test_mixed_2d_and_3d_points_detect_3d_geom_type(
      self, coords1: str, coords2: str
  ) -> None:
    # Upstream: test_ogr_geojson_3d_geom_type
    with gdal.OpenEx(
        '{"type": "FeatureCollection", "features":['
        '{"type": "Feature", "geometry": {"type":"Point",'
        f'"coordinates":{coords1}}}, "properties": null}},'
        '{"type": "Feature", "geometry": {"type":"Point",'
        f'"coordinates":{coords2}}}, "properties": null}}'
        ']}',
        gdal.OF_VECTOR | gdal.OF_READONLY,
    ) as ds:
      self.assertEqual(ds.GetLayer(0).GetGeomType(), ogr.wkbPoint25D)

  def test_update_features_in_loop(self) -> None:
    # Upstream: test_ogr_geojson_update_in_loop
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_upd_loop/') as tmpdir:
      cases = [
          (
              (
                  '{"type": "FeatureCollection", "name": "test", "features":'
                  '[{ "type": "Feature", "properties": { "foo": 1 },'
                  ' "geometry": null },'
                  ' { "type": "Feature", "properties": { "foo": 2 },'
                  ' "geometry": null }]}'
              ),
              [0, 1],
          ),
          (
              (
                  '{"type": "FeatureCollection", "name": "test", "features":'
                  '[{ "type": "Feature", "id": 0, "properties": { "foo": 1 },'
                  ' "geometry": null },'
                  ' { "type": "Feature", "properties": { "foo": 2 }, "id": 1,'
                  ' "geometry": null }]}'
              ),
              [0, 1],
          ),
          (
              (
                  '{"type": "FeatureCollection", "name": "test", "features":'
                  '[{ "type": "Feature", "id": 1, "properties": { "foo": 1 },'
                  ' "geometry": null },'
                  ' { "type": "Feature", "properties": { "foo": 2 }, "id": 3,'
                  ' "geometry": null }]}'
              ),
              [1, 3],
          ),
      ]
      for idx, (content, expected_fids) in enumerate(cases):
        filename = f'{tmpdir}/case_{idx}.json'
        with self.subTest(case=idx, expected_fids=expected_fids):
          gdal.FileFromMemBuffer(filename, content)
          with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.GA_Update) as ds:
            layer = ds.GetLayer()
            fids = []
            for feature in layer:
              fids.append(feature.GetFID())
              self.assertEqual(layer.SetFeature(feature), ogr.OGRERR_NONE)
            self.assertEqual(fids, expected_fids)

  def test_feature_starting_with_coordinates(self) -> None:
    # Upstream: test_ogr_geojson_starting_with_coordinates
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_start_coords/') as tmpdir:
      filename = f'{tmpdir}/temp.json'
      gdal.FileFromMemBuffer(
          filename,
          '{ "coordinates": [' + (' ' * 10000) + '2,49], "type": "Point"}',
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
        self.assertEqual(ds.GetLayerCount(), 1)
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self.CheckFeatureGeometry(
            lyr.GetNextFeature(), ogr.CreateGeometryFromWkt('POINT (2 49)')
        )

  def test_feature_starting_with_geometry_coordinates(self) -> None:
    # Upstream: test_ogr_geojson_starting_with_geometry_coordinates
    with gcore_util.VsimemCleanupDir(
        '/vsimem/geojson_start_geom_coords/'
    ) as tmpdir:
      filename = f'{tmpdir}/temp.json'
      gdal.FileFromMemBuffer(
          filename,
          '{ "geometry": {"coordinates": ['
          + (' ' * 10000)
          + '2,49], "type": "Point"}, "type": "Feature", "properties": {} }',
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
        self.assertEqual(ds.GetLayerCount(), 1)
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self.CheckFeatureGeometry(
            lyr.GetNextFeature(), ogr.CreateGeometryFromWkt('POINT (2 49)')
        )

  @parameterized.named_parameters(
      {
          'testcase_name': 'point',
          'start': '{"type":"Point","coordinates":[',
          'end': '2,49]}',
          'exp_wkt': 'POINT (2 49)',
      },
      {
          'testcase_name': 'linestring',
          'start': '{"type":"LineString","coordinates":[[',
          'end': '2,49],[3,50]]}',
          'exp_wkt': 'LINESTRING (2 49,3 50)',
      },
      {
          'testcase_name': 'polygon',
          'start': '{"type":"Polygon","coordinates":[[[',
          'end': '0,0],[0,1],[1,1],[0,0]]]}',
          'exp_wkt': 'POLYGON ((0 0,0 1,1 1,0 0))',
      },
      {
          'testcase_name': 'multipoint',
          'start': '{"type":"MultiPoint","coordinates":[[',
          'end': '2,49]]}',
          'exp_wkt': 'MULTIPOINT ((2 49))',
      },
      {
          'testcase_name': 'multilinestring',
          'start': '{"type":"MultiLineString","coordinates":[[[',
          'end': '2,49],[3,50]]]}',
          'exp_wkt': 'MULTILINESTRING ((2 49,3 50))',
      },
      {
          'testcase_name': 'multipolygon',
          'start': '{"type":"MultiPolygon","coordinates":[[[[',
          'end': '0,0],[0,1],[1,1],[0,0]]]]}',
          'exp_wkt': 'MULTIPOLYGON (((0 0,0 1,1 1,0 0)))',
      },
      {
          'testcase_name': 'geometrycollection',
          'start': '{"type":"GeometryCollection","geometries":[',
          'end': ']}',
          'exp_wkt': 'GEOMETRYCOLLECTION EMPTY',
      },
  )
  def test_feature_starting_with_geometry_type(
      self, start: str, end: str, exp_wkt: str
  ) -> None:
    # Upstream: test_ogr_geojson_starting_with_geometry_type
    with gcore_util.VsimemCleanupDir(
        f'/vsimem/{self._testMethodName}/'
    ) as tmpdir:
      filename = f'{tmpdir}/temp.json'
      gdal.FileFromMemBuffer(
          filename,
          '{ "geometry":'
          + start
          + (' ' * 10000)
          + end
          + ', "type":"Feature","properties":{}}',
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
        self.assertEqual(ds.GetLayerCount(), 1)
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self._check_topo_geometry(
            lyr.GetNextFeature(), ogr.CreateGeometryFromWkt(exp_wkt)
        )

  def test_write_and_read_float32_properties(self) -> None:
    # Upstream: test_ogr_geojson_write_float32
    def _cast_as_float(x: float) -> float:
      return struct.unpack('f', struct.pack('f', x))[0]

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_float32/') as tmpdir:
      filename = f'{tmpdir}/test_ogr_geojson_write_float32.json'
      expected_list = [
          123.0,
          0.35,
          0.15,
          0.12345678,
          1.2345678e-15,
          1.2345678e15,
          0.12345679,
      ]
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('foo')
        fld_defn = ogr.FieldDefn('float32', ogr.OFTReal)
        fld_defn.SetSubType(ogr.OFSTFloat32)
        lyr.CreateField(fld_defn)

        fld_defn = ogr.FieldDefn('float32list', ogr.OFTRealList)
        fld_defn.SetSubType(ogr.OFSTFloat32)
        lyr.CreateField(fld_defn)

        f = ogr.Feature(lyr.GetLayerDefn())
        f['float32'] = _cast_as_float(0.35)
        f['float32list'] = [
            _cast_as_float(v)
            for v in (
                123.0,
                0.35,
                0.15,
                0.12345678,
                1.2345678e-15,
                1.2345678e15,
                0.123456789,
            )
        ]
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      data = data.replace('e+0', 'e+').replace('e-0', 'e-')
      self.assertIn('"float32": 0.35,', data)
      self.assertIn(
          '"float32list": [ 123.0, 0.35, 0.15, 0.12345678, 1.2345678e-15,'
          ' 1.2345678e+15, 0.12345679 ]',
          data,
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        feat = ds.GetLayer(0).GetNextFeature()
        self.assertAlmostEqual(feat['float32'], 0.35, places=7)
        self.assertEqual(len(feat['float32list']), len(expected_list))
        for got_val, exp_val in zip(feat['float32list'], expected_list):
          self.assertAlmostEqual(
              got_val, exp_val, delta=max(1e-7 * abs(exp_val), 1e-18)
          )

  def test_write_float_exponential_without_dot(self) -> None:
    # Upstream: test_ogr_geojson_write_float_exponential_without_dot
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_float_exp/') as tmpdir:
      filename = (
          f'{tmpdir}/test_ogr_geojson_write_float_exponential_without_dot.json'
      )
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('foo')
        fld_defn = ogr.FieldDefn('float32', ogr.OFTReal)
        fld_defn.SetSubType(ogr.OFSTFloat32)
        lyr.CreateField(fld_defn)
        lyr.CreateField(ogr.FieldDefn('float64', ogr.OFTReal))

        f = ogr.Feature(lyr.GetLayerDefn())
        f['float32'] = 1e-7
        f['float64'] = 1e-8
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      self.assertRegex(data, r'"float32":\s*1e-0?7(?:\s|,|\})')
      self.assertRegex(data, r'"float64":\s*1e-0?8(?:\s|,|\})')
      self.assertEqual(
          json.loads(data)['features'][0]['properties'],
          {'float32': 1e-7, 'float64': 1e-8},
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        feat = ds.GetLayer(0).GetNextFeature()
        self.assertAlmostEqual(feat['float32'], 1e-7, places=12)
        self.assertAlmostEqual(feat['float64'], 1e-8, places=15)

  def test_feature_starting_with_big_properties(self) -> None:
    # Upstream: test_ogr_geojson_feature_starting_with_big_properties
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_big_props/') as tmpdir:
      filename = (
          f'{tmpdir}/test_ogr_geojson_feature_starting_with_big_properties.json'
      )
      gdal.FileFromMemBuffer(
          filename,
          '{"properties":{"foo":"%s"},"type":"Feature","geometry":null}'
          % ('x' * 10000),
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
        self.assertEqual(ds.GetLayerCount(), 1)
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self.assertEqual(lyr.GetNextFeature()['foo'], 'x' * 10000)

  def test_export_geometry_axis_order(self) -> None:
    # Upstream: test_ogr_geojson_export_geometry_axis_order
    # EPSG:4326 and lat,long data order.
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(4326)
    sr.SetAxisMappingStrategy(osr.OAMS_AUTHORITY_COMPLIANT)
    g = ogr.CreateGeometryFromWkt('POINT (49 2)')
    g.AssignSpatialReference(sr)
    before_wkt = g.ExportToWkt()
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {'type': 'Point', 'coordinates': [2.0, 49.0]},
    )
    self.assertEqual(g.ExportToWkt(), before_wkt)

    # EPSG:4326 and long,lat data order.
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(4326)
    sr.SetAxisMappingStrategy(osr.OAMS_TRADITIONAL_GIS_ORDER)
    g = ogr.CreateGeometryFromWkt('POINT (2 49)')
    g.AssignSpatialReference(sr)
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {'type': 'Point', 'coordinates': [2.0, 49.0]},
    )

    # CRS84 with long,lat CRS and data order.
    sr = osr.SpatialReference()
    sr.SetFromUserInput('OGC:CRS84')
    g = ogr.CreateGeometryFromWkt('POINT (2 49)')
    g.AssignSpatialReference(sr)
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {'type': 'Point', 'coordinates': [2.0, 49.0]},
    )

    # Projected CRS with easting, northing order.
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(32631)
    g = ogr.CreateGeometryFromWkt('POINT (2 49)')
    g.AssignSpatialReference(sr)
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {'type': 'Point', 'coordinates': [2.0, 49.0]},
    )

    # Projected CRS with northing, easting order.
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(2393)
    sr.SetAxisMappingStrategy(osr.OAMS_AUTHORITY_COMPLIANT)
    g = ogr.CreateGeometryFromWkt('POINT (49 2)')
    g.AssignSpatialReference(sr)
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {'type': 'Point', 'coordinates': [2.0, 49.0]},
    )

    # No CRS.
    g = ogr.CreateGeometryFromWkt('POINT (2 49)')
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {'type': 'Point', 'coordinates': [2.0, 49.0]},
    )

  def test_sparse_fields(self) -> None:
    # Upstream: test_ogr_geojson_sparse_fields
    filepath = ogr_util.GetTestFilePath('geojson/sparse_fields.geojson')
    with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      defn = ds.GetLayer(0).GetLayerDefn()
      field_names = [
          defn.GetFieldDefn(i).GetName() for i in range(defn.GetFieldCount())
      ]
      self.assertEqual(
          field_names,
          ['C', 'B', 'A', 'D', 'E_prev', 'E', 'E_next', 'F', 'X'],
      )

  @parameterized.named_parameters(
      {'testcase_name': 'bare_point', 'relpath': 'point.geojson'},
      {
          'testcase_name': 'feature_collection',
          'relpath': 'geojson/featurecollection_point.json',
      },
  )
  def test_default_crs_4326(self, relpath: str) -> None:
    # Upstream: test_ogr_geojson_crs_4326
    with gdal.OpenEx(
        ogr_util.GetTestFilePath(relpath), gdal.OF_VECTOR | gdal.OF_READONLY
    ) as ds:
      srs = ds.GetLayer(0).GetSpatialRef()
      self.assertEqual(srs.GetAuthorityCode(None), '4326')
      self.assertEqual(srs.GetDataAxisToSRSAxisMapping(), [2, 1])

  @parameterized.named_parameters(
      {'testcase_name': 'pointz', 'relpath': 'geojson/pointz.json'},
      {
          'testcase_name': 'feature_collection',
          'relpath': 'geojson/featurecollection_pointz.json',
      },
  )
  def test_default_3d_crs_4979(self, relpath: str) -> None:
    # Upstream: test_ogr_geojson_crs_4979
    with gdal.OpenEx(
        ogr_util.GetTestFilePath(relpath), gdal.OF_VECTOR | gdal.OF_READONLY
    ) as ds:
      srs = ds.GetLayer(0).GetSpatialRef()
      self.assertEqual(srs.GetAuthorityCode(None), '4979')
      self.assertEqual(srs.GetDataAxisToSRSAxisMapping(), [2, 1, 3])

  def test_write_rfc7946_from_3d_crs(self) -> None:
    # Upstream: test_ogr_geojson_write_rfc7946_from_3d_crs
    srs_4979 = osr.SpatialReference()
    srs_4979.ImportFromEPSG(4979)
    srs_4979.SetAxisMappingStrategy(osr.OAMS_TRADITIONAL_GIS_ORDER)

    srs_4326_5773 = osr.SpatialReference()
    srs_4326_5773.SetFromUserInput('EPSG:4326+5773')
    srs_4326_5773.SetAxisMappingStrategy(osr.OAMS_TRADITIONAL_GIS_ORDER)

    ct = osr.CoordinateTransformation(srs_4979, srs_4326_5773)
    lon, lat, z = ct.TransformPoint(2, 49, 100)

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_3d_crs/') as tmpdir:
      filename = f'{tmpdir}/out.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('out', srs=srs_4326_5773, options=['RFC7946=YES'])
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(
            ogr.CreateGeometryFromWkt(f'POINT({lon:.17g} {lat:.17g} {z:.17g})')
        )
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      self.assertIn('"coordinates": [ 2.0, 49.0, 100.0', data)
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetSpatialRef().GetAuthorityCode(None), '4979')
        self.CheckFeatureGeometry(
            lyr.GetNextFeature(),
            ogr.CreateGeometryFromWkt('POINT Z (2 49 100)'),
        )

  def test_large_linestring_object_size_limit(self) -> None:
    # Upstream: test_ogr_geojson_feature_large
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_large/') as tmpdir:
      filename = f'{tmpdir}/test_ogr_geojson_feature_large.json'
      coords = ','.join(['[0,0]' for _ in range(10 * 1024)])
      gdal.FileFromMemBuffer(
          filename,
          '{"type":"FeatureCollection","features":[{"type":"Feature",'
          '"properties":{},"geometry":{"type":"LineString",'
          '"coordinates":['
          + coords
          + ']}}]}',
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        feat = lyr.GetNextFeature()
        geom = feat.GetGeometryRef()
        self.assertIsNotNone(geom)
        self.assertEqual(geom.GetPointCount(), 10 * 1024)

      with (
          gdal.config_option('OGR_GEOJSON_MAX_OBJ_SIZE', '0'),
          gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
      ):
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        feat = lyr.GetNextFeature()
        geom = feat.GetGeometryRef()
        self.assertIsNotNone(geom)
        self.assertEqual(geom.GetPointCount(), 10 * 1024)

      with (
          gdal.config_option('OGR_GEOJSON_MAX_OBJ_SIZE', '0.1'),
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError,
              r'GeoJSON object too complex/large|Failed to read GeoJSON data',
          ),
      ):
        gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY)

  # No vsicurl/webserver in google3:
  # - test_ogr_geojson_read_from_http
  # - test_ogr_geojson_read_from_http_with_GDAL_HTTP_HEADERS
  # - test_ogr_geojson_read_from_http_with_GDAL_HTTP_HEADERS_Accept
  # - test_ogr_geojson_read_from_http_with_GDAL_HTTP_HEADERS_overriding_Accept

  def test_ogr2ogr_nln_overrides_layer_name(self) -> None:
    # Upstream: test_ogr_geojson_ogr2ogr_nln_with_input_dataset_having_name
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_nln/') as tmpdir:
      filename = f'{tmpdir}/nln_override.geojson'
      with gdal.VectorTranslate(
          filename,
          '{"type":"FeatureCollection","name":"to_be_overriden","features":[]}',
          layerName='newName',
      ) as _:
        pass
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetLayer(0).GetName(), 'newName')

  def _verify_ids_0_1_null_unset(self, conn: str) -> None:
    with gdal.OpenEx(conn, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      lyr = ds.GetLayer(0)
      f = lyr.GetNextFeature()
      self.assertEqual(f.GetFID(), 0)
      self.assertEqual(f['id'], 0)
      self.assertEqual(f['seq'], 0)
      f = lyr.GetNextFeature()
      self.assertEqual(f.GetFID(), 1)
      self.assertEqual(f['id'], 1)
      self.assertEqual(f['seq'], 1)
      f = lyr.GetNextFeature()
      self.assertEqual(f.GetFID(), 2)
      self.assertIsNone(f['id'])
      self.assertEqual(f['seq'], 2)
      f = lyr.GetNextFeature()
      self.assertEqual(f.GetFID(), 3)
      self.assertFalse(f.IsFieldSet('id'))
      self.assertEqual(f['seq'], 3)
      self.assertIsNone(lyr.GetNextFeature())

      for i in range(4):
        f = lyr.GetFeature(i)
        self.assertEqual(f.GetFID(), i)
        self.assertEqual(f['seq'], i)

  def test_ids_0_1_null_unset_from_file(self) -> None:
    # Upstream: test_ogr_geojson_ids_0_1_null_unset
    self._verify_ids_0_1_null_unset(
        ogr_util.GetTestFilePath('geojson/ids_0_1_null_unset.json')
    )

  def test_ids_0_1_null_unset_inline(self) -> None:
    # Upstream: test_ogr_geojson_ids_0_1_null_unset
    content = pathlib.Path(
        ogr_util.GetTestFilePath('geojson/ids_0_1_null_unset.json')
    ).read_text(encoding='ascii')
    self._verify_ids_0_1_null_unset(content)

  def _verify_duplicate_ids_features_and_random_access(
      self,
      lyr: ogr.Layer,
      f0: ogr.Feature,
      f1: ogr.Feature,
      f2: ogr.Feature,
  ) -> None:
    self.assertEqual(f0.GetFID(), 0)
    self.assertEqual(f0['id'], 0)
    self.assertEqual(f0['seq'], 0)
    self.assertEqual(f1.GetFID(), 1)
    self.assertEqual(f1['id'], 1)
    self.assertEqual(f1['seq'], 1)
    self.assertEqual(f2.GetFID(), 2)
    self.assertIsNone(f2['id'])
    self.assertEqual(f2['seq'], 2)
    f3 = lyr.GetNextFeature()
    self.assertEqual(f3.GetFID(), 3)
    self.assertEqual(f3['id'], 1)
    self.assertEqual(f3['seq'], 3)
    f4 = lyr.GetNextFeature()
    self.assertEqual(f4.GetFID(), 4)
    self.assertIsNone(f4['id'])
    self.assertEqual(f4['seq'], 4)
    self.assertIsNone(lyr.GetNextFeature())

    gdal.ErrorReset()
    for i in range(5):
      f = lyr.GetFeature(i)
      self.assertEqual(f.GetFID(), i)
      self.assertEqual(f['seq'], i)
    self.assertEqual(gdal.GetLastErrorType(), gdal.CE_None)

  def test_duplicate_ids_warning_from_file(self) -> None:
    # Upstream: test_ogr_geojson_ids_0_1_null_1_null
    filepath = ogr_util.GetTestFilePath('geojson/ids_0_1_null_1_null.json')
    with gdal.quiet_errors():
      gdal.ErrorReset()
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        f0 = lyr.GetNextFeature()
        self.assertEqual(gdal.GetLastErrorType(), gdal.CE_Warning)
        f1 = lyr.GetNextFeature()
        f2 = lyr.GetNextFeature()
        self._verify_duplicate_ids_features_and_random_access(lyr, f0, f1, f2)

  def test_duplicate_ids_warning_inline(self) -> None:
    # Upstream: test_ogr_geojson_ids_0_1_null_1_null
    content = pathlib.Path(
        ogr_util.GetTestFilePath('geojson/ids_0_1_null_1_null.json')
    ).read_text(encoding='ascii')
    with gdal.quiet_errors():
      gdal.ErrorReset()
      with gdal.OpenEx(content, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(gdal.GetLastErrorType(), gdal.CE_Warning)
        lyr = ds.GetLayer(0)
        f0 = lyr.GetNextFeature()
        f1 = lyr.GetNextFeature()
        f2 = lyr.GetNextFeature()
        self._verify_duplicate_ids_features_and_random_access(lyr, f0, f1, f2)

  # No test_ogrsf binary in google3 - test_ogr_geojson_test_ogrsf
  # No test_ogrsf binary in google3 - test_ogr_geojson_test_ogrsf_update

  @parameterized.named_parameters(
      {
          'testcase_name': 'str_float_obj',
          'properties': ['a_string', 42.0, {'a_field': 'a_value'}],
      },
      {
          'testcase_name': 'str_int_obj',
          'properties': ['a_string', 42, {'a_field': 'a_value'}],
      },
      {
          'testcase_name': 'str_obj_int',
          'properties': ['a_string', {'a_field': 'a_value'}, 42],
      },
      {
          'testcase_name': 'int_str_obj',
          'properties': [42, 'a_string', {'a_field': 'a_value'}],
      },
      {
          'testcase_name': 'int_obj_str',
          'properties': [42, {'a_field': 'a_value'}, 'a_string'],
      },
      {
          'testcase_name': 'obj_int_str',
          'properties': [{'a_field': 'a_value'}, 42, 'a_string'],
      },
      {
          'testcase_name': 'obj_str_int',
          'properties': [{'a_field': 'a_value'}, 'a_string', 42],
      },
  )
  def test_mixed_type_promotion_ordering(
      self, properties: list[object]
  ) -> None:
    # Upstream: test_ogr_geojson_mixed_type_promotion
    with gcore_util.VsimemCleanupDir(
        f'/vsimem/{self._testMethodName}/'
    ) as tmpdir:
      filename = f'{tmpdir}/temp.json'
      jdata = {
          'type': 'FeatureCollection',
          'features': [
              {'type': 'Feature', 'properties': {'prop0': prop_val}}
              for prop_val in properties
          ],
      }
      gdal.FileFromMemBuffer(filename, json.dumps(jdata))
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        fld_def = ds.GetLayer(0).GetLayerDefn().GetFieldDefn(0)
        self.assertEqual(fld_def.GetTypeName(), 'String')
        self.assertEqual(fld_def.GetSubType(), ogr.OFSTJSON)

  def test_coordinate_precision_round_trip(self) -> None:
    # Upstream: test_ogr_geojson_coordinate_precision
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_coord_prec/') as tmpdir:
      filename = f'{tmpdir}/test_ogr_geojson_coordinate_precision.json'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer(
            'foo', options=['COORDINATE_PRECISION=1', 'WRITE_BBOX=YES']
        )
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(ogr.CreateGeometryFromWkt('POINT (1.23456789 2.3456789)'))
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      self.assertIn('"bbox": [ 1.2, 2.3, 1.2, 2.3 ]', data)
      self.assertIn('"coordinates": [ 1.2, 2.3 ]', data)
      self.assertNotIn('3456', data)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        prec = lyr.GetLayerDefn().GetGeomFieldDefn(0).GetCoordinatePrecision()
        self.assertEqual(prec.GetXYResolution(), 1e-1)
        self.CheckFeatureGeometry(
            lyr.GetNextFeature(), ogr.CreateGeometryFromWkt('POINT (1.2 2.3)')
        )

  def test_native_data_round_trip_mixed_property_types(self) -> None:
    # Upstream: test_ogr_geojson_field_types
    test_data = (
        '{"type":"FeatureCollection","name":"My Collection","features":['
        '{ "type": "Feature", "properties": { "prop0": 42 },'
        ' "geometry": { "type": "Point", "coordinates": [ 102.0, 0.5 ] } },'
        '{ "type": "Feature", "properties": { "prop0": "42" },'
        ' "geometry": { "type": "Point", "coordinates": [ 102.0, 0.5 ] } },'
        '{ "type": "Feature", "properties": { "prop0": "astring" },'
        ' "geometry": { "type": "Point", "coordinates": [ 102.0, 0.5 ] } },'
        '{ "type": "Feature", "properties": { "prop0": { "nested": 75 } },'
        ' "geometry": { "type": "Point", "coordinates": [ 102.0, 0.5 ] } },'
        '{ "type": "Feature", "properties": { "prop0": { "a": "b" } },'
        ' "geometry": { "type": "Point", "coordinates": [ 102.0, 0.5 ] } }'
        ']}'
    )
    with (
        gcore_util.VsimemCleanupDir('/vsimem/geojson_field_types/') as tmpdir,
        gdal.OpenEx(
            test_data,
            gdal.OF_VECTOR | gdal.OF_READONLY,
            open_options=['NATIVE_DATA=TRUE'],
        ) as srcds,
    ):
      filename = f'{tmpdir}/test_ogr_geojson_field_types.json'
      with gdal.VectorTranslate(
          filename, srcds, options='-f GeoJSON -lco NATIVE_DATA=TRUE'
      ) as _:
        pass
      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      self.assertIn('{ "prop0": "42" }', data)
      self.assertIn('{ "prop0": "astring" }', data)
      self.assertIn('{ "prop0": { "nested": 75 } }', data)
      self.assertIn('{ "prop0": 42 }', data)
      self.assertIn('{ "prop0": { "a": "b" } }', data)

  def test_open_with_non_c_locale(self) -> None:
    # Upstream: test_ogr_geojson_open_with_non_c_locale
    original_locale = locale.setlocale(locale.LC_ALL)
    try:
      found_non_dot_locale = False
      for candidate in ('de_DE.UTF-8', 'fr_FR.UTF-8', ''):
        try:
          locale.setlocale(locale.LC_ALL, candidate)
        except locale.Error:
          continue
        if locale.localeconv()['decimal_point'] != '.':
          found_non_dot_locale = True
          break
      if not found_non_dot_locale:
        self.skipTest('cannot set a locale where decimal_point is not dot')
      self._verify_point_read()
    finally:
      locale.setlocale(locale.LC_ALL, original_locale)

  def test_write_geometry_validity_fixing_rfc7946(self) -> None:
    # Upstream: test_ogr_geojson_write_geometry_validity_fixing_rfc7946
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_fix_rfc7946/') as tmpdir:
      filename = f'{tmpdir}/valid_rfc7946.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        srs = osr.SpatialReference()
        srs.ImportFromEPSG(32632)
        lyr = ds.CreateLayer('foo', srs=srs, options=['RFC7946=YES'])
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(
            ogr.CreateGeometryFromWkt(
                'CURVEPOLYGON (COMPOUNDCURVE ((318049.787'
                ' 5688446.432,318056.628 5688447.908),CIRCULARSTRING'
                ' (318056.628 5688447.908,318055.204 5688448.31,318054.25'
                ' 5688449.44),(318054.25 5688449.44,318049.487'
                ' 5688471.421,318049.381 5688471.91,318046.45'
                ' 5688471.278,318051.318 5688448.807),CIRCULARSTRING'
                ' (318051.318 5688448.807,318051.039 5688447.306,318049.787'
                ' 5688446.432)))'
            )
        )
        lyr.CreateFeature(f)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        f = ds.GetLayer(0).GetNextFeature()
        self.assertTrue(f.GetGeometryRef().IsValid())
        self.assertIn(
            '((6.3889058 51.3181847,', f.GetGeometryRef().ExportToWkt()
        )

  def test_write_geometry_validity_fixing(self) -> None:
    # Upstream: test_ogr_geojson_write_geometry_validity_fixing
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_fix_geom/') as tmpdir:
      filename = f'{tmpdir}/valid.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        srs = osr.SpatialReference()
        srs.ImportFromEPSG(4326)
        lyr = ds.CreateLayer('foo', srs=srs, options=['COORDINATE_PRECISION=7'])
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(
            ogr.CreateGeometryFromWkt(
                'CURVEPOLYGON ((6.38889863954163 51.3181827925179,'
                '6.38899594962816 51.3181982385094,'
                '6.38899341741945 51.3181982023144,'
                '6.38899088736512 51.3181982771017,'
                '6.3889883718375 51.3181984625056,'
                '6.3889858831369 51.3181987576155,'
                '6.38898343343252 51.3181991609928,'
                '6.38898103470357 51.3181996706617,'
                '6.38897869867934 51.3182002841327,'
                '6.38897643678313 51.3182009984033,'
                '6.38897426007491 51.3182018099849,'
                '6.38897217919885 51.3182027149033,'
                '6.38897020433018 51.3182037087387,'
                '6.38896834512585 51.3182047866288,'
                '6.38896661067703 51.3182059433019,'
                '6.38896500946527 51.3182071731038,'
                '6.3889635493198 51.3182084700195,'
                '6.38896223738132 51.3182098277102,'
                '6.38896108006473 51.3182112395339,'
                '6.38888158690724 51.3184071643413,'
                '6.3888798178826 51.3184115229661,'
                '6.38883812537253 51.3184049086286,'
                '6.38891937389822 51.3182046159251,'
                '6.38891977479799 51.3182034182797,'
                '6.38892004565215 51.3182022064019,'
                '6.38892018522285 51.318200985823,'
                '6.38892019287242 51.3181997621242,'
                '6.38892006856587 51.3181985408984,'
                '6.38891981287105 51.3181973277249,'
                '6.38891942695666 51.3181961281515,'
                '6.38891891258675 51.3181949476556,'
                '6.38891827211159 51.3181937916355,'
                '6.38891750845846 51.3181926653737,'
                '6.38891662511696 51.3181915740195,'
                '6.38891562612488 51.3181905225562,'
                '6.3889145160472 51.3181895157905,'
                '6.38891329995705 51.3181885583257,'
                '6.38891198341239 51.318187654536,'
                '6.38891057242995 51.3181868085505,'
                '6.38890907345788 51.3181860242377,'
                '6.388907493347 51.3181853051815,'
                '6.38890583931839 51.3181846546672,'
                '6.38890411893121 51.3181840756684,'
                '6.38890234004799 51.3181835708295,'
                '6.38890051079796 51.3181831424602,'
                '6.38889863954163 51.3181827925179))'
            )
        )
        lyr.CreateFeature(f)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        f = ds.GetLayer(0).GetNextFeature()
        self.assertTrue(f.GetGeometryRef().IsValid())

  def test_arrow_stream_mixed_timezone(self) -> None:
    # Upstream: test_ogr_geojson_arrow_stream_mixed_timezone
    # Omit GetArrowStreamAsPyArrow checks since pyarrow is not a dependency in
    # google3; verify WriteArrow C Data Interface path.
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_arrow_mix/') as tmpdir:
      filename = f'{tmpdir}/mixed_tz.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test', geom_type=ogr.wkbPoint)
        lyr.CreateField(ogr.FieldDefn('datetime', ogr.OFTDateTime))
        for dt in (
            None,
            '2022-05-31T12:34:56.789Z',
            None,
            '2022-05-31T12:34:56.789+01:00',
            '2022-05-31T12:34:56.789-01:00',
        ):
          f = ogr.Feature(lyr.GetLayerDefn())
          if dt is not None:
            f.SetField('datetime', dt)
          lyr.CreateFeature(f)

      with (
          gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
          gdal.GetDriverByName('MEM').Create(
              '', 0, 0, 0, gdal.GDT_Unknown
          ) as mem_ds,
      ):
        mem_lyr = mem_ds.CreateLayer('test', geom_type=ogr.wkbPoint)
        mem_lyr.WriteArrow(ds.GetLayer(0))
        self.assertEqual(mem_lyr.GetFeatureCount(), 5)
        self.assertIsNone(mem_lyr.GetNextFeature()['datetime'])
        self.assertEqual(
            mem_lyr.GetNextFeature()['datetime'], '2022/05/31 12:34:56.789+00'
        )
        self.assertIsNone(mem_lyr.GetNextFeature()['datetime'])
        self.assertEqual(
            mem_lyr.GetNextFeature()['datetime'], '2022/05/31 11:34:56.789+00'
        )
        self.assertEqual(
            mem_lyr.GetNextFeature()['datetime'], '2022/05/31 13:34:56.789+00'
        )

  @parameterized.named_parameters(
      {
          'testcase_name': 'plus_05',
          'dt1': '2022-05-31T12:34:56.789+05:00',
          'dt2': '2022-05-31T13:34:56.789+05:00',
          'expected_first': '2022/05/31 12:34:56.789+05',
      },
      {
          'testcase_name': 'minus_05',
          'dt1': '2022-05-31T12:34:56.789-05:00',
          'dt2': '2022-05-31T13:34:56.789-05:00',
          'expected_first': '2022/05/31 12:34:56.789-05',
      },
      {
          'testcase_name': 'mixed_utc_and_naive',
          'dt1': '2022-05-31T12:34:56.789Z',
          'dt2': '2022-05-31T13:34:56.789',
          'expected_first': '2022/05/31 12:34:56.789',
      },
  )
  def test_arrow_stream_timezone_write_arrow(
      self, dt1: str, dt2: str, expected_first: str
  ) -> None:
    # Upstream: test_ogr_geojson_arrow_stream_timezone_write_arrow
    with gcore_util.VsimemCleanupDir(
        f'/vsimem/{self._testMethodName}/'
    ) as tmpdir:
      filename = f'{tmpdir}/tz.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        lyr = ds.CreateLayer('test', geom_type=ogr.wkbPoint)
        lyr.CreateField(ogr.FieldDefn('datetime', ogr.OFTDateTime))
        for dt in (dt1, dt2):
          f = ogr.Feature(lyr.GetLayerDefn())
          f.SetField('datetime', dt)
          lyr.CreateFeature(f)

      with (
          gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
          gdal.GetDriverByName('MEM').Create(
              '', 0, 0, 0, gdal.GDT_Unknown
          ) as mem_ds,
      ):
        mem_lyr = mem_ds.CreateLayer('test', geom_type=ogr.wkbPoint)
        mem_lyr.WriteArrow(ds.GetLayer(0))
        f = mem_lyr.GetNextFeature()
        self.assertEqual(f['datetime'], expected_first)

  def test_foreign_members_collection_option(self) -> None:
    # Upstream: test_ogr_geojson_foreign_members_collection
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_fm_coll/') as tmpdir:
      filename = f'{tmpdir}/test_ogr_geojson_foreign_members_collection.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        brace_err_re = (
            r'Value of FOREIGN_MEMBERS_COLLECTION should start with \{'
            r' and end with \}'
        )
        for opt, err_re in [
            ('FOREIGN_MEMBERS_COLLECTION=invalid', brace_err_re),
            ('FOREIGN_MEMBERS_COLLECTION={invalid', brace_err_re),
            (
                'FOREIGN_MEMBERS_COLLECTION={invalid}',
                'Value of FOREIGN_MEMBERS_COLLECTION is invalid JSON',
            ),
        ]:
          with (
              self.subTest(option=opt),
              gdal.quiet_errors(),
              self.assertRaisesRegex(RuntimeError, err_re),
          ):
            ds.CreateLayer('test', geom_type=ogr.wkbNone, options=[opt])

        ds.CreateLayer(
            'test',
            geom_type=ogr.wkbNone,
            options=['FOREIGN_MEMBERS_COLLECTION={"foo":"bar"}'],
        )

      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      self.assertIn(
          '{\n"type": "FeatureCollection",\n"foo":"bar",\n"name": "test",',
          data,
      )

  def test_foreign_members_feature_option(self) -> None:
    # Upstream: test_ogr_geojson_foreign_members_feature
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_fm_feat/') as tmpdir:
      filename = f'{tmpdir}/test_ogr_geojson_foreign_members_feature.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        brace_err_re = (
            r'Value of FOREIGN_MEMBERS_FEATURE should start with \{'
            r' and end with \}'
        )
        for opt, err_re in [
            ('FOREIGN_MEMBERS_FEATURE=invalid', brace_err_re),
            ('FOREIGN_MEMBERS_FEATURE={invalid', brace_err_re),
            (
                'FOREIGN_MEMBERS_FEATURE={invalid}',
                'Value of FOREIGN_MEMBERS_FEATURE is invalid JSON',
            ),
        ]:
          with (
              self.subTest(option=opt),
              gdal.quiet_errors(),
              self.assertRaisesRegex(RuntimeError, err_re),
          ):
            ds.CreateLayer('test', geom_type=ogr.wkbNone, options=[opt])

        lyr = ds.CreateLayer(
            'test',
            geom_type=ogr.wkbNone,
            options=['FOREIGN_MEMBERS_FEATURE={"foo":"bar"}'],
        )
        lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))

      data = gcore_util.vsi_read_file_as_string(filename, max_size=10000)
      self.assertIn(
          '{\n"type": "FeatureCollection",\n"name": "test",\n"features": [\n'
          '{ "type": "Feature", "properties": { }, "geometry": null,'
          ' "foo":"bar"}\n]\n}',
          data,
      )

  def test_get_extent_3d_and_filters(self) -> None:
    # Upstream: test_ogr_json_getextent3d
    jdata = (
        '{\n'
        '  "type": "FeatureCollection",\n'
        '  "features": [\n'
        '    {"type": "Feature", "properties": {"foo": "bar"},'
        ' "geometry": {"type": "%s", "coordinates": %s}},\n'
        '    {"type": "Feature", "properties": {"foo": "baz"},'
        ' "geometry": {"type": "%s", "coordinates": %s}}\n'
        '  ]\n'
        '}'
    )
    inf = float('inf')
    ninf = float('-inf')

    with gcore_util.VsimemCleanupDir('/vsimem/geojson_ext3d/') as tmpdir:
      # 3D points.
      pts3d_path = f'{tmpdir}/ext3d_3d.json'
      gdal.FileFromMemBuffer(
          pts3d_path, jdata % ('Point', '[1, 1, 1]', 'Point', '[2, 2, 2]')
      )
      gdal.ErrorReset()
      with gdal.OpenEx(pts3d_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetLayerDefn().GetGeomFieldCount(), 1)
        self.assertEqual(lyr.GetExtent(), (1.0, 2.0, 1.0, 2.0))
        self.assertEqual(lyr.GetExtent3D(), (1.0, 2.0, 1.0, 2.0, 1.0, 2.0))

      # 2D points + attribute & spatial filters.
      pts2d_path = f'{tmpdir}/ext3d_2d.json'
      gdal.FileFromMemBuffer(
          pts2d_path, jdata % ('Point', '[1, 1]', 'Point', '[2, 2]')
      )
      with gdal.OpenEx(pts2d_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        lyr = ds.GetLayer(0)
        self.assertTrue(lyr.TestCapability(ogr.OLCFastGetExtent3D))
        self.assertTrue(lyr.TestCapability(ogr.OLCFastGetExtent))
        self.assertEqual(lyr.GetExtent(), (1.0, 2.0, 1.0, 2.0))
        self.assertEqual(lyr.GetExtent3D(), (1.0, 2.0, 1.0, 2.0, inf, ninf))

        lyr.SetAttributeFilter("foo = 'baz'")
        self.assertFalse(lyr.TestCapability(ogr.OLCFastGetExtent3D))
        self.assertFalse(lyr.TestCapability(ogr.OLCFastGetExtent))
        self.assertEqual(lyr.GetExtent(), (2.0, 2.0, 2.0, 2.0))
        self.assertEqual(lyr.GetExtent3D(), (2.0, 2.0, 2.0, 2.0, inf, ninf))

        lyr.SetAttributeFilter(None)
        self.assertTrue(lyr.TestCapability(ogr.OLCFastGetExtent3D))
        self.assertTrue(lyr.TestCapability(ogr.OLCFastGetExtent))
        self.assertEqual(lyr.GetExtent(), (1.0, 2.0, 1.0, 2.0))
        self.assertEqual(lyr.GetExtent3D(), (1.0, 2.0, 1.0, 2.0, inf, ninf))

        lyr.SetSpatialFilterRect(1.5, 1.5, 2.5, 2.5)
        self.assertFalse(lyr.TestCapability(ogr.OLCFastGetExtent3D))
        self.assertFalse(lyr.TestCapability(ogr.OLCFastGetExtent))
        self.assertEqual(lyr.GetExtent(), (2.0, 2.0, 2.0, 2.0))
        self.assertEqual(lyr.GetExtent3D(), (2.0, 2.0, 2.0, 2.0, inf, ninf))

      # Mixed 2D/3D points.
      mix_path = f'{tmpdir}/ext3d_mix.json'
      gdal.FileFromMemBuffer(
          mix_path, jdata % ('Point', '[1, 1, 1]', 'Point', '[2, 2]')
      )
      with gdal.OpenEx(mix_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetExtent(), (1.0, 2.0, 1.0, 2.0))
        self.assertEqual(lyr.GetExtent3D(), (1.0, 2.0, 1.0, 2.0, 1.0, 1.0))

      # Mixed geometry types.
      mix_types_path = f'{tmpdir}/ext3d_mix_types.json'
      gdal.FileFromMemBuffer(
          mix_types_path,
          jdata
          % ('Point', '[1, 1, 1]', 'LineString', '[[2, 2, 2], [3, 3, 3]]'),
      )
      with gdal.OpenEx(mix_types_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(gdal.GetLastErrorMsg(), '')
        lyr = ds.GetLayer(0)
        self.assertEqual(
            lyr.GetLayerDefn().GetGeomFieldDefn(0).GetType(), ogr.wkbUnknown
        )

      # Polygon, polygon with hole, mixed 2D/3D series.
      for idx, (json_doc, exp_ext, exp_ext3d) in enumerate([
          (
              (
                  '{"type": "FeatureCollection", "features": [{"type":'
                  ' "Feature", "properties": {}, "geometry": {"type":'
                  ' "Polygon", "coordinates": [[[1, 1], [2, 1], [2, 2], [1, 2],'
                  ' [1, 1]]]}}]}'
              ),
              (1.0, 2.0, 1.0, 2.0),
              (1.0, 2.0, 1.0, 2.0, inf, ninf),
          ),
          (
              (
                  '{"type": "FeatureCollection", "features": [{"type":'
                  ' "Feature", "properties": {}, "geometry": {"type":'
                  ' "Polygon", "coordinates": [[[1, 1], [2, 1], [2, 2], [1, 2],'
                  ' [1, 1]], [[1.5, 1.5], [1.5, 1.6], [1.6, 1.6], [1.6, 1.5],'
                  ' [1.5, 1.5]]]}}]}'
              ),
              (1.0, 2.0, 1.0, 2.0),
              (1.0, 2.0, 1.0, 2.0, inf, ninf),
          ),
          (
              (
                  '{"type": "FeatureCollection", "features": ['
                  '{"type": "Feature", "properties": {}, "geometry":'
                  ' {"type": "Point", "coordinates": [1, 1]}},'
                  '{"type": "Feature", "properties": {}, "geometry":'
                  ' {"type": "LineString", "coordinates": [[2, 2], [3, 3]]}},'
                  '{"type": "Feature", "properties": {}, "geometry":'
                  ' {"type": "Polygon", "coordinates":'
                  ' [[[4, 4], [5, 4], [5, 5], [4, 5], [4, 4]]]}},'
                  '{"type": "Feature", "properties": {}, "geometry":'
                  ' {"type": "Polygon", "coordinates":'
                  ' [[[6, 6], [7, 6], [7, 7], [6, 7], [6, 6]],'
                  ' [[6.5, 6.5], [6.5, 6.6], [6.6, 6.6], [6.6, 6.5],'
                  ' [6.5, 6.5]]]}}]}'
              ),
              (1.0, 7.0, 1.0, 7.0),
              (1.0, 7.0, 1.0, 7.0, inf, ninf),
          ),
          (
              (
                  '{"type": "FeatureCollection", "features": [{"type":'
                  ' "Feature", "properties": {}, "geometry": {"type": "Point",'
                  ' "coordinates": [1, 1, 1]}},{"type": "Feature",'
                  ' "properties": {}, "geometry": {"type": "LineString",'
                  ' "coordinates": [[2, 2, 2], [3, 3, 3]]}},{"type": "Feature",'
                  ' "properties": {}, "geometry": {"type": "Polygon",'
                  ' "coordinates": [[[4, 4, 4], [5, 4, 4], [5, 5, 5], [4, 5,'
                  ' 5], [4, 4, 4]]]}},{"type": "Feature", "properties": {},'
                  ' "geometry": {"type": "Polygon", "coordinates": [[[6, 6, 6],'
                  ' [7, 6, 6], [7, 7, 7], [6, 7, 7], [6, 6, 6]], [[6.5, 6.5,'
                  ' 6.5], [6.5, 6.6, 6.5], [6.6, 6.6, 6.5], [6.6, 6.5, 6.5],'
                  ' [6.5, 6.5, 6.5]]]}}]}'
              ),
              (1.0, 7.0, 1.0, 7.0),
              (1.0, 7.0, 1.0, 7.0, 1.0, 7.0),
          ),
          (
              (
                  '{"type": "FeatureCollection", "features": [{"type":'
                  ' "Feature", "properties": {}, "geometry": {"type":'
                  ' "GeometryCollection", "geometries": [{"type": "Point",'
                  ' "coordinates": [6, 7]}, {"type": "Polygon", "coordinates":'
                  ' [[[3, 4, 2], [5, 4, 4], [5, 5, 5], [4, 5, 5], [3, 4,'
                  ' 2]]]}]}}]}'
              ),
              (3.0, 6.0, 4.0, 7.0),
              (3.0, 6.0, 4.0, 7.0, 2.0, 5.0),
          ),
      ]):
        case_path = f'{tmpdir}/ext3d_case_{idx}.json'
        with self.subTest(geom_case=idx):
          gdal.FileFromMemBuffer(case_path, json_doc)
          with gdal.OpenEx(case_path, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
            self.assertEqual(gdal.GetLastErrorMsg(), '')
            lyr = ds.GetLayer(0)
            self.assertEqual(lyr.GetExtent(), exp_ext)
            self.assertEqual(lyr.GetExtent3D(), exp_ext3d)

  def test_geom_coordinate_precision_round_trip(self) -> None:
    # Upstream: test_ogr_geojson_geom_coord_precision
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_gprec/') as tmpdir:
      filename = f'{tmpdir}/test.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        geom_fld = ogr.GeomFieldDefn('geometry', ogr.wkbUnknown)
        prec = ogr.CreateGeomCoordinatePrecision()
        prec.Set(1e-5, 1e-3, 0)
        geom_fld.SetCoordinatePrecision(prec)
        lyr = ds.CreateLayerFromGeomFieldDefn('test', geom_fld)
        prec = lyr.GetLayerDefn().GetGeomFieldDefn(0).GetCoordinatePrecision()
        self.assertEqual(prec.GetXYResolution(), 1e-5)
        self.assertEqual(prec.GetZResolution(), 1e-3)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(
            ogr.CreateGeometryFromWkt('POINT(1.23456789 2.34567891 9.87654321)')
        )
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
      self.assertIn(b'"xy_coordinate_resolution"', data)
      self.assertIn(b'"z_coordinate_resolution"', data)
      self.assertIn(b'"coordinates": [ 1.23457, 2.34568, 9.877 ]', data)

      # Append feature.
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        prec = lyr.GetLayerDefn().GetGeomFieldDefn(0).GetCoordinatePrecision()
        self.assertEqual(prec.GetXYResolution(), 1e-5)
        self.assertEqual(prec.GetZResolution(), 1e-3)
        f = ogr.Feature(lyr.GetLayerDefn())
        f.SetGeometry(
            ogr.CreateGeometryFromWkt('POINT(2.23456789 3.34567891 8.87654321)')
        )
        lyr.CreateFeature(f)

      data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
      self.assertIn(b'"coordinates": [ 1.23457, 2.34568, 9.877 ]', data)
      self.assertIn(b'"coordinates": [ 2.23457, 3.34568, 8.877 ]', data)

      # Modify existing feature.
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        prec = lyr.GetLayerDefn().GetGeomFieldDefn(0).GetCoordinatePrecision()
        self.assertEqual(prec.GetXYResolution(), 1e-5)
        self.assertEqual(prec.GetZResolution(), 1e-3)
        f = lyr.GetNextFeature()
        f.SetGeometry(
            ogr.CreateGeometryFromWkt(
                'POINT(-2.23456789 -3.34567891 -8.87654321)'
            )
        )
        lyr.SetFeature(f)

      data = gcore_util.vsi_read_file_as_bytes(filename, max_size=10000)
      self.assertIn(b'"coordinates": [ -2.23457, -3.34568, -8.877 ]', data)
      self.assertIn(b'"coordinates": [ 2.23457, 3.34568, 8.877 ]', data)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        prec = lyr.GetLayerDefn().GetGeomFieldDefn(0).GetCoordinatePrecision()
        self.assertEqual(prec.GetXYResolution(), 1e-5)
        self.assertEqual(prec.GetZResolution(), 1e-3)
        self.CheckFeatureGeometry(
            lyr.GetNextFeature(),
            ogr.CreateGeometryFromWkt('POINT Z (-2.23457 -3.34568 -8.877)'),
        )
        self.CheckFeatureGeometry(
            lyr.GetNextFeature(),
            ogr.CreateGeometryFromWkt('POINT Z (2.23457 3.34568 8.877)'),
        )

  def test_geom_coordinate_precision_rfc7946(self) -> None:
    # Upstream: test_ogr_geojson_geom_coord_precision_rfc7946
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_gprec_rfc/') as tmpdir:
      filename = f'{tmpdir}/test.geojson'
      with self.driver.Create(filename, 0, 0, 0, gdal.GDT_Unknown) as ds:
        geom_fld = ogr.GeomFieldDefn('geometry', ogr.wkbUnknown)
        prec = ogr.CreateGeomCoordinatePrecision()
        prec.Set(1e-3, 1e-3, 0)
        geom_fld.SetCoordinatePrecision(prec)
        srs = osr.SpatialReference()
        srs.SetFromUserInput('EPSG:32631+3855')
        geom_fld.SetSpatialRef(srs)
        lyr = ds.CreateLayerFromGeomFieldDefn('test', geom_fld, ['RFC7946=YES'])
        prec = lyr.GetLayerDefn().GetGeomFieldDefn(0).GetCoordinatePrecision()
        self.assertAlmostEqual(prec.GetXYResolution(), 8.983152841195214e-09)
        self.assertEqual(prec.GetZResolution(), 1e-3)

      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        prec = (
            ds.GetLayer(0)
            .GetLayerDefn()
            .GetGeomFieldDefn(0)
            .GetCoordinatePrecision()
        )
        self.assertAlmostEqual(prec.GetXYResolution(), 8.983152841195214e-09)
        self.assertEqual(prec.GetZResolution(), 1e-3)

  def test_open_with_feature_type_non_jsonfg(self) -> None:
    # Upstream: test_ogr_geojson_open_with_feature_type_non_jsonfg
    filepath = ogr_util.GetTestFilePath('geojson/featuretype.json')
    with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      self.assertEqual(ds.GetDriver().GetDescription(), 'GeoJSON')
      self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 1)

  def test_open_jsonfg_falls_back_to_geojson(self) -> None:
    # Upstream: test_ogr_geojson_open_jsonfg_with_geojson
    self.assertIsNone(gdal.GetDriverByName('JSONFG'))
    filepath = ogr_util.GetTestFilePath('jsonfg/crs_none.json')
    for allowed in ([], ['GeoJSON']):
      with self.subTest(allowed_drivers=allowed):
        with gdal.OpenEx(
            filepath, gdal.OF_VECTOR | gdal.OF_READONLY, allowed_drivers=allowed
        ) as ds:
          self.assertEqual(ds.GetDriver().GetDescription(), 'GeoJSON')
          self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 1)

  def test_identify_jsonfg_falls_back_to_geojson(self) -> None:
    # Upstream: test_ogr_geojson_identify_jsonfg_with_geojson
    self.assertIsNone(gdal.GetDriverByName('JSONFG'))
    filepath = ogr_util.GetTestFilePath('jsonfg/crs_none.json')
    self.assertEqual(
        gdal.IdentifyDriverEx(
            filepath, allowed_drivers=['GeoJSON']
        ).GetDescription(),
        'GeoJSON',
    )
    self.assertEqual(
        gdal.IdentifyDriverEx(filepath).GetDescription(), 'GeoJSON'
    )

  def test_feature_with_type_topology_property(self) -> None:
    # Upstream: test_ogr_geojson_feature_with_type_topology_property
    filepath = ogr_util.GetTestFilePath(
        'geojson/feature_with_type_Topology_property.json'
    )
    with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      self.assertEqual(ds.GetDriver().GetDescription(), 'GeoJSON')
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetFeatureCount(), 1)
      self.assertEqual(lyr.GetNextFeature()['type'], 'Topology')

  def test_force_opening_beyond_header_scan_and_url(self) -> None:
    # Upstream: test_ogr_geojson_force_opening
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_force/') as tmpdir:
      filename = f'{tmpdir}/test.json'
      gdal.FileFromMemBuffer(
          filename,
          b'{'
          + b' ' * (1000 * 1000)
          + b' "type": "FeatureCollection", "features":[]}',
      )
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError,
              r'not recognized as being in a supported file format',
          ),
      ):
        gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY)

      with gdal.OpenEx(
          filename,
          gdal.OF_VECTOR | gdal.OF_READONLY,
          allowed_drivers=['GeoJSON'],
      ) as ds:
        self.assertEqual(ds.GetDriver().GetDescription(), 'GeoJSON')
        self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 0)

      drv = gdal.IdentifyDriverEx(
          'http://example.com', allowed_drivers=['GeoJSON']
      )
      self.assertEqual(drv.GetDescription(), 'GeoJSON')

  def test_force_opening_stacta_falls_back_to_geojson(self) -> None:
    # Upstream: test_ogr_geojson_force_opening_stacta
    self.assertIsNone(gdal.GetDriverByName('STACTA'))
    filepath = ogr_util.GetTestFilePath('stacta/test.json')
    for allowed in ([], ['GeoJSON']):
      with self.subTest(allowed_drivers=allowed):
        with gdal.OpenEx(
            filepath, gdal.OF_VECTOR | gdal.OF_READONLY, allowed_drivers=allowed
        ) as ds:
          self.assertEqual(ds.GetDriver().GetDescription(), 'GeoJSON')
          self.assertEqual(ds.GetLayer(0).GetFeatureCount(), 1)

  @staticmethod
  def _schema_override_sample_json() -> str:
    return json.dumps({
        'type': 'FeatureCollection',
        'features': [{
            'type': 'Feature',
            'properties': {
                'str': '1',
                'int': 2,
                'real': 3.4,
                'bool': 1,
                'int_str': '2',
                'real_str': '3.4',
                'json_str': '{"foo": 1}',
                'uuid_str': '123e4567-e89b-12d3-a456-426614174000',
            },
            'geometry': {'type': 'Point', 'coordinates': [1, 2]},
        }],
    })

  @parameterized.named_parameters(
      {
          'testcase_name': 'default_inferred',
          'open_options': [],
          'expected_fields': [
              ('str', ogr.OFTString, ogr.OFSTNone),
              ('int', ogr.OFTInteger, ogr.OFSTNone),
              ('real', ogr.OFTReal, ogr.OFSTNone),
              ('bool', ogr.OFTInteger, ogr.OFSTNone),
              ('int_str', ogr.OFTString, ogr.OFSTNone),
              ('real_str', ogr.OFTString, ogr.OFSTNone),
              ('json_str', ogr.OFTString, ogr.OFSTNone),
              ('uuid_str', ogr.OFTString, ogr.OFSTNone),
          ],
          'expected_width_prec': {},
          'expected_values': {'str': '1', 'int': 2},
      },
      {
          'testcase_name': 'patch_str_to_integer',
          'open_options': [
              'OGR_SCHEMA={"layers": [{"name": "test_point", "fields":'
              ' [{ "name": "str", "type": "Integer" }]}]}'
          ],
          'expected_fields': [
              ('str', ogr.OFTInteger, ogr.OFSTNone),
              ('int', ogr.OFTInteger, ogr.OFSTNone),
              ('real', ogr.OFTReal, ogr.OFSTNone),
              ('bool', ogr.OFTInteger, ogr.OFSTNone),
              ('int_str', ogr.OFTString, ogr.OFSTNone),
              ('real_str', ogr.OFTString, ogr.OFSTNone),
              ('json_str', ogr.OFTString, ogr.OFSTNone),
              ('uuid_str', ogr.OFTString, ogr.OFSTNone),
          ],
          'expected_width_prec': {},
          'expected_values': {'str': 1, 'int': 2},
      },
      {
          'testcase_name': 'full_schema_json_and_uuid',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "test_point",'
              ' "schemaType": "Full", "fields": [{ "name": "json_str",'
              ' "subType": "JSON", "newName": "json_str" },'
              ' {"name": "uuid_str", "subType": "UUID" }]}]}'
          ],
          'expected_fields': [
              ('json_str', ogr.OFTString, ogr.OFSTJSON),
              ('uuid_str', ogr.OFTString, ogr.OFSTUUID),
          ],
          'expected_width_prec': {},
          'expected_values': {
              'json_str': '{"foo": 1}',
              'uuid_str': '123e4567-e89b-12d3-a456-426614174000',
          },
      },
      {
          'testcase_name': 'patch_real_width_and_precision',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "test_point", "fields":'
              ' [{ "name": "real", "width": 7, "precision": 3 }]}]}'
          ],
          'expected_fields': [
              ('str', ogr.OFTString, ogr.OFSTNone),
              ('int', ogr.OFTInteger, ogr.OFSTNone),
              ('real', ogr.OFTReal, ogr.OFSTNone),
              ('bool', ogr.OFTInteger, ogr.OFSTNone),
              ('int_str', ogr.OFTString, ogr.OFSTNone),
              ('real_str', ogr.OFTString, ogr.OFSTNone),
              ('json_str', ogr.OFTString, ogr.OFSTNone),
              ('uuid_str', ogr.OFTString, ogr.OFSTNone),
          ],
          'expected_width_prec': {'real': (7, 3)},
          'expected_values': {'str': '1', 'int': 2, 'real': 3.4},
      },
      {
          'testcase_name': 'patch_int_bool_and_real_int16',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "test_point", "fields":'
              ' [{ "name": "int", "subType": "Boolean" }, { "name": "real",'
              ' "type": "Integer", "subType": "Int16" }]}]}'
          ],
          'expected_fields': [
              ('str', ogr.OFTString, ogr.OFSTNone),
              ('int', ogr.OFTInteger, ogr.OFSTBoolean),
              ('real', ogr.OFTInteger, ogr.OFSTInt16),
              ('bool', ogr.OFTInteger, ogr.OFSTNone),
              ('int_str', ogr.OFTString, ogr.OFSTNone),
              ('real_str', ogr.OFTString, ogr.OFSTNone),
              ('json_str', ogr.OFTString, ogr.OFSTNone),
              ('uuid_str', ogr.OFTString, ogr.OFSTNone),
          ],
          'expected_width_prec': {},
          'expected_values': {'str': '1', 'int': 1},
      },
      {
          'testcase_name': 'patch_str_fields_to_numeric',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "test_point", "fields":'
              ' [{ "name": "int_str", "type": "Integer" },'
              ' { "name": "real_str", "type": "Real" }]}]}'
          ],
          'expected_fields': [
              ('str', ogr.OFTString, ogr.OFSTNone),
              ('int', ogr.OFTInteger, ogr.OFSTNone),
              ('real', ogr.OFTReal, ogr.OFSTNone),
              ('bool', ogr.OFTInteger, ogr.OFSTNone),
              ('int_str', ogr.OFTInteger, ogr.OFSTNone),
              ('real_str', ogr.OFTReal, ogr.OFSTNone),
              ('json_str', ogr.OFTString, ogr.OFSTNone),
              ('uuid_str', ogr.OFTString, ogr.OFSTNone),
          ],
          'expected_width_prec': {},
          'expected_values': {
              'str': '1',
              'int': 2,
              'int_str': 2,
              'real_str': 3.4,
          },
      },
  )
  def test_schema_override(
      self,
      open_options: list[str],
      expected_fields: list[tuple[str, int, int]],
      expected_width_prec: dict[str, tuple[int, int]],
      expected_values: dict[str, object],
  ) -> None:
    # Upstream: test_ogr_geojson_schema_override
    with gcore_util.VsimemCleanupDir(
        f'/vsimem/{self._testMethodName}/'
    ) as tmpdir:
      json_file = f'{tmpdir}/test_point.json'
      gdal.FileFromMemBuffer(json_file, self._schema_override_sample_json())
      with gdal.OpenEx(
          json_file,
          gdal.OF_VECTOR | gdal.OF_READONLY,
          open_options=open_options,
          allowed_drivers=['GeoJSON'],
      ) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        defn = lyr.GetLayerDefn()
        self.assertLen(expected_fields, defn.GetFieldCount())
        for i, (exp_name, exp_type, exp_subtype) in enumerate(expected_fields):
          fld = defn.GetFieldDefn(i)
          self.assertEqual(fld.GetName(), exp_name)
          self.assertEqual(fld.GetType(), exp_type)
          self.assertEqual(fld.GetSubType(), exp_subtype)
        for field_name, (width, prec) in expected_width_prec.items():
          fld = defn.GetFieldDefn(defn.GetFieldIndex(field_name))
          self.assertEqual(fld.GetWidth(), width)
          self.assertEqual(fld.GetPrecision(), prec)
        feat = lyr.GetNextFeature()
        for field_name, exp_val in expected_values.items():
          self.assertEqual(feat.GetField(field_name), exp_val)

  @parameterized.named_parameters(
      {
          'testcase_name': 'unsupported_field_type',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "test_point", "fields":'
              ' [{ "name": "str", "type": "xxxxx" }]}]}'
          ],
          'expected_error': 'Unsupported field type: xxxxx for field str',
      },
      {
          'testcase_name': 'field_not_found',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "test_point", "fields":'
              ' [{ "name": "xxxxx", "type": "String",'
              ' "newName": "new_str" }]}]}'
          ],
          'expected_error': 'Field xxxxx not found',
      },
      {
          'testcase_name': 'layer_not_found',
          'open_options': [
              'OGR_SCHEMA={ "layers": [{"name": "xxxxx", "fields":'
              ' [{ "name": "str", "type": "String" }]}]}'
          ],
          'expected_error': 'Layer xxxxx not found',
      },
  )
  def test_schema_override_errors(
      self, open_options: list[str], expected_error: str
  ) -> None:
    # Upstream: test_ogr_geojson_schema_override
    with gcore_util.VsimemCleanupDir(
        f'/vsimem/{self._testMethodName}/'
    ) as tmpdir:
      json_file = f'{tmpdir}/test_point.json'
      gdal.FileFromMemBuffer(json_file, self._schema_override_sample_json())
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, re.escape(expected_error)),
      ):
        gdal.OpenEx(
            json_file,
            gdal.OF_VECTOR | gdal.OF_READONLY,
            open_options=open_options,
            allowed_drivers=['GeoJSON'],
        )

  def test_schema_override_wildcard_layer_src_type(self) -> None:
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_schema_wild/') as tmpdir:
      json_file = f'{tmpdir}/test_point.json'
      gdal.FileFromMemBuffer(
          json_file,
          json.dumps({
              'type': 'FeatureCollection',
              'features': [{
                  'type': 'Feature',
                  'properties': {'i': 42, 'flag': True, 'r': 1.5, 's': 'abc'},
                  'geometry': {'type': 'Point', 'coordinates': [1, 2]},
              }],
          }),
      )
      schema = json.dumps({
          'layers': [{
              'name': '*',
              'fields': [{'srcType': 'Integer', 'type': 'Integer64'}],
          }]
      })
      with gdal.OpenEx(
          json_file,
          gdal.OF_VECTOR | gdal.OF_READONLY,
          open_options=[f'OGR_SCHEMA={schema}'],
      ) as ds:
        lyr = ds.GetLayer(0)
        defn = lyr.GetLayerDefn()
        self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTInteger64)
        self.assertEqual(defn.GetFieldDefn(1).GetType(), ogr.OFTInteger64)
        self.assertEqual(defn.GetFieldDefn(1).GetSubType(), ogr.OFSTNone)
        self.assertEqual(defn.GetFieldDefn(2).GetType(), ogr.OFTReal)
        self.assertEqual(defn.GetFieldDefn(3).GetType(), ogr.OFTString)
        feat = lyr.GetNextFeature()
        self.assertEqual(feat['i'], 42)
        self.assertEqual(feat['flag'], 1)
        self.assertEqual(feat['r'], 1.5)
        self.assertEqual(feat['s'], 'abc')

  @parameterized.named_parameters(
      {'testcase_name': 'default', 'open_options': []},
      {'testcase_name': 'auto', 'open_options': ['FOREIGN_MEMBERS=AUTO']},
      {'testcase_name': 'stac', 'open_options': ['FOREIGN_MEMBERS=STAC']},
  )
  def test_foreign_members_stac_flattened(
      self, open_options: list[str]
  ) -> None:
    # Upstream: test_ogr_geojson_foreign_members
    filepath = ogr_util.GetTestFilePath('geojson/stac_item.json')
    with gdal.OpenEx(
        filepath,
        gdal.OF_VECTOR | gdal.OF_READONLY,
        open_options=open_options,
    ) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 39)
      f = lyr.GetNextFeature()
      self.assertEqual(f['stac_version'], '1.0.0')
      self.assertEqual(f['assets.thumbnail.title'], 'Thumbnail image')
      self.assertEqual(
          json.loads(f['assets.thumbnail.alternate']),
          {
              's3': {
                  'storage:platform': 'AWS',
                  'storage:requester_pays': True,
                  'href': 's3://example/thumb_small.jpeg',
              }
          },
      )

  def test_foreign_members_all_preserved_unflattened(self) -> None:
    # Upstream: test_ogr_geojson_foreign_members
    filepath = ogr_util.GetTestFilePath('geojson/stac_item.json')
    with gdal.OpenEx(
        filepath,
        gdal.OF_VECTOR | gdal.OF_READONLY,
        open_options=['FOREIGN_MEMBERS=ALL'],
    ) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 35)
      f = lyr.GetNextFeature()
      self.assertEqual(f['stac_version'], '1.0.0')
      assets = json.loads(f['assets'])
      self.assertEqual(assets['thumbnail']['title'], 'Thumbnail image')

  def test_foreign_members_none_ignored(self) -> None:
    # Upstream: test_ogr_geojson_foreign_members
    filepath = ogr_util.GetTestFilePath('geojson/stac_item.json')
    with gdal.OpenEx(
        filepath,
        gdal.OF_VECTOR | gdal.OF_READONLY,
        open_options=['FOREIGN_MEMBERS=NONE'],
    ) as ds:
      defn = ds.GetLayer(0).GetLayerDefn()
      self.assertEqual(defn.GetFieldCount(), 29)
      self.assertEqual(defn.GetFieldIndex('stac_version'), -1)
      self.assertEqual(defn.GetFieldIndex('assets'), -1)

  @parameterized.named_parameters(
      {'testcase_name': 'point_missing', 'geojson_obj': {'type': 'Point'}},
      {
          'testcase_name': 'point_null',
          'geojson_obj': {'type': 'Point', 'coordinates': None},
      },
      {
          'testcase_name': 'point_str',
          'geojson_obj': {'type': 'Point', 'coordinates': 'invalid'},
      },
      {
          'testcase_name': 'point_empty_list',
          'geojson_obj': {'type': 'Point', 'coordinates': []},
      },
      {
          'testcase_name': 'point_1_coord',
          'geojson_obj': {'type': 'Point', 'coordinates': [1]},
      },
      {
          'testcase_name': 'point_null_x',
          'geojson_obj': {'type': 'Point', 'coordinates': [None, 2]},
      },
      {
          'testcase_name': 'point_str_x',
          'geojson_obj': {'type': 'Point', 'coordinates': ['invalid', 2]},
      },
      {
          'testcase_name': 'multipoint_missing',
          'geojson_obj': {'type': 'MultiPoint'},
      },
      {
          'testcase_name': 'multipoint_null',
          'geojson_obj': {'type': 'MultiPoint', 'coordinates': None},
      },
      {
          'testcase_name': 'multipoint_str',
          'geojson_obj': {'type': 'MultiPoint', 'coordinates': 'invalid'},
      },
      {
          'testcase_name': 'multipoint_list_str',
          'geojson_obj': {'type': 'MultiPoint', 'coordinates': ['invalid']},
      },
      {
          'testcase_name': 'multipoint_nested_str',
          'geojson_obj': {
              'type': 'MultiPoint',
              'coordinates': [['invalid', 2]],
          },
      },
      {
          'testcase_name': 'linestring_missing',
          'geojson_obj': {'type': 'LineString'},
      },
      {
          'testcase_name': 'linestring_null',
          'geojson_obj': {'type': 'LineString', 'coordinates': None},
      },
      {
          'testcase_name': 'linestring_str',
          'geojson_obj': {'type': 'LineString', 'coordinates': 'invalid'},
      },
      {
          'testcase_name': 'linestring_list_str',
          'geojson_obj': {'type': 'LineString', 'coordinates': ['invalid']},
      },
      {
          'testcase_name': 'linestring_nested_str',
          'geojson_obj': {
              'type': 'LineString',
              'coordinates': [['invalid', 2]],
          },
      },
      {
          'testcase_name': 'multilinestring_missing',
          'geojson_obj': {'type': 'MultiLineString'},
      },
      {
          'testcase_name': 'multilinestring_null',
          'geojson_obj': {'type': 'MultiLineString', 'coordinates': None},
      },
      {
          'testcase_name': 'multilinestring_str',
          'geojson_obj': {'type': 'MultiLineString', 'coordinates': 'invalid'},
      },
      {
          'testcase_name': 'polygon_missing',
          'geojson_obj': {'type': 'Polygon'},
      },
      {
          'testcase_name': 'polygon_null',
          'geojson_obj': {'type': 'Polygon', 'coordinates': None},
      },
      {
          'testcase_name': 'polygon_str',
          'geojson_obj': {'type': 'Polygon', 'coordinates': 'invalid'},
      },
      {
          'testcase_name': 'polygon_list_str',
          'geojson_obj': {'type': 'Polygon', 'coordinates': ['invalid']},
      },
      {
          'testcase_name': 'polygon_nested_str',
          'geojson_obj': {'type': 'Polygon', 'coordinates': [['invalid']]},
      },
      {
          'testcase_name': 'polygon_coord_str',
          'geojson_obj': {
              'type': 'Polygon',
              'coordinates': [[['invalid', 2]]],
          },
      },
      {
          'testcase_name': 'multipolygon_missing',
          'geojson_obj': {'type': 'MultiPolygon'},
      },
      {
          'testcase_name': 'multipolygon_null',
          'geojson_obj': {'type': 'MultiPolygon', 'coordinates': None},
      },
      {
          'testcase_name': 'multipolygon_str',
          'geojson_obj': {'type': 'MultiPolygon', 'coordinates': 'invalid'},
      },
  )
  def test_invalid_geometry_rejected(
      self, geojson_obj: dict[str, object]
  ) -> None:
    # Upstream: test_ogr_geojson_invalid_geoms
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(RuntimeError, r'Failed to read GeoJSON data'),
    ):
      gdal.OpenEx(json.dumps(geojson_obj), gdal.OF_VECTOR | gdal.OF_READONLY)

  @parameterized.named_parameters(
      {
          'testcase_name': 'multilinestring_list_str',
          'geojson_obj': {
              'type': 'MultiLineString',
              'coordinates': ['invalid'],
          },
          'expected_err_type': gdal.CE_Failure,
      },
      {
          'testcase_name': 'multilinestring_nested_str',
          'geojson_obj': {
              'type': 'MultiLineString',
              'coordinates': [['invalid']],
          },
          'expected_err_type': gdal.CE_Failure,
      },
      {
          'testcase_name': 'multilinestring_coord_str',
          'geojson_obj': {
              'type': 'MultiLineString',
              'coordinates': [[['invalid', 2]]],
          },
          'expected_err_type': gdal.CE_Failure,
      },
      {
          'testcase_name': 'multipolygon_list_str',
          'geojson_obj': {
              'type': 'MultiPolygon',
              'coordinates': ['invalid'],
          },
          'expected_err_type': gdal.CE_Warning,
      },
      {
          'testcase_name': 'multipolygon_nested_str',
          'geojson_obj': {
              'type': 'MultiPolygon',
              'coordinates': [['invalid']],
          },
          'expected_err_type': gdal.CE_Failure,
      },
      {
          'testcase_name': 'multipolygon_ring_str',
          'geojson_obj': {
              'type': 'MultiPolygon',
              'coordinates': [[['invalid']]],
          },
          'expected_err_type': gdal.CE_Failure,
      },
      {
          'testcase_name': 'multipolygon_coord_str',
          'geojson_obj': {
              'type': 'MultiPolygon',
              'coordinates': [[[['invalid', 2]]]],
          },
          'expected_err_type': gdal.CE_Failure,
      },
  )
  def test_invalid_multi_geometry_yields_empty_geom_with_error(
      self, geojson_obj: dict[str, object], expected_err_type: int
  ) -> None:
    # Upstream: test_ogr_geojson_invalid_geoms
    gdal.ErrorReset()
    with gdal.quiet_errors():
      with gdal.OpenEx(
          json.dumps(geojson_obj), gdal.OF_VECTOR | gdal.OF_READONLY
      ) as ds:
        self.assertEqual(gdal.GetLastErrorType(), expected_err_type)
        self.assertNotEqual(gdal.GetLastErrorMsg(), '')
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        feat = lyr.GetNextFeature()
        geom = feat.GetGeometryRef()
        self.assertIsNotNone(geom)
        self.assertTrue(geom.IsEmpty())

  def test_sqlite_dialect_id_property(self) -> None:
    # Upstream: test_ogr_geojson_sqlite_dialect_id_property
    self.assertIsNotNone(gdal.GetDriverByName('SQLite'))

    j = {
        'type': 'FeatureCollection',
        'name': 'test',
        'features': [{
            'type': 'Feature',
            'properties': {'id': 5, 'foo': 'bar'},
            'geometry': None,
        }],
    }
    with gdal.OpenEx(json.dumps(j), gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetFIDColumn(), 'id')
      self.assertEqual(lyr.GetLayerDefn().GetFieldDefn(0).GetName(), 'id')

      for sql in (
          'SELECT * FROM test',
          'SELECT * FROM test WHERE id = 5',
          'SELECT * FROM test WHERE ROWID = 5',
      ):
        with self.subTest(sql=sql), ds.ExecuteSQL(sql, dialect='SQLite') as l2:
          self.assertEqual(l2.GetFeatureCount(), 1)
          f = l2.GetNextFeature()
          self.assertEqual(f['id'], 5)
          self.assertEqual(f['foo'], 'bar')

  def test_invalid_number_rejected(self) -> None:
    # Upstream: test_ogr_geojson_invalid_number
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_bad_num/') as tmpdir:
      filename = f'{tmpdir}/valid_big_int.json'
      gdal.FileFromMemBuffer(
          filename,
          '{"type": "FeatureCollection", "features": ['
          '{"type": "Feature", "properties":'
          ' {"foo": 12345678123456781234567812345678}, "geometry": null}]}',
      )
      with gdal.OpenEx(filename, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        f = ds.GetLayer(0).GetNextFeature()
        self.assertEqual(f['foo'], float(12345678123456781234567812345678))

      for idx, (content, err_msg) in enumerate([
          (
              (
                  '{"type": "FeatureCollection", "features": [{"type":'
                  ' "Feature", "properties": {"foo":'
                  ' 123456781234567-81234567812345678}, "geometry": null}]}'
              ),
              'Unrecognized number: 123456781234567-81234567812345678',
          ),
          (
              (
                  '{"type": "FeatureCollection", "features": [{"type":'
                  ' "Feature", "properties": {"foo":'
                  ' 12345678.1234567-81234567812345678}, "geometry": null}]}'
              ),
              'Unrecognized number: 12345678.1234567-81234567812345678',
          ),
          (
              '{"":{"":"","features":[{"":4a},0]}}',
              'Unrecognized number: 4a',
          ),
      ]):
        bad_path = f'{tmpdir}/bad_{idx}.json'
        gdal.FileFromMemBuffer(bad_path, content)
        with (
            self.subTest(bad_case=idx),
            gdal.quiet_errors(),
            self.assertRaisesRegex(RuntimeError, re.escape(err_msg)),
        ):
          gdal.OpenEx(bad_path, gdal.OF_VECTOR | gdal.OF_READONLY)

  def test_export_nested_geometrycollection_with_curve_to_json(self) -> None:
    # Upstream: test_ogr_geojson_export_to_json_geom_collection_with_curve
    g = ogr.CreateGeometryFromWkt(
        'GEOMETRYCOLLECTION('
        'GEOMETRYCOLLECTION(CIRCULARSTRING EMPTY),POINT (0 0))'
    )
    self.assertEqual(
        json.loads(g.ExportToJson()),
        {
            'type': 'GeometryCollection',
            'geometries': [
                {
                    'type': 'GeometryCollection',
                    'geometries': [{'type': 'LineString', 'coordinates': []}],
                },
                {'type': 'Point', 'coordinates': [0.0, 0.0]},
            ],
        },
    )

  def test_geometry_as_collection_and_attributes_skip(self) -> None:
    content = json.dumps({
        'type': 'FeatureCollection',
        'features': [{
            'type': 'Feature',
            'properties': {'a': 'one', 'b': 2},
            'geometry': {'type': 'Point', 'coordinates': [1, 2]},
        }],
    })
    with (
        gdal.config_option('GEOMETRY_AS_COLLECTION', 'YES'),
        gdal.config_option('ATTRIBUTES_SKIP', 'YES'),
        gdal.OpenEx(content, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
    ):
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 0)
      self.CheckFeatureGeometry(
          lyr.GetNextFeature(),
          ogr.CreateGeometryFromWkt('GEOMETRYCOLLECTION (POINT (1 2))'),
      )

  def test_first_pass_limits_max_bytes_and_features(self) -> None:
    # Separate feature 1 and feature 2 with >40960 bytes of whitespace so
    # chunk 1 parses feature 1 alone and chunk 2 holds feature 2.
    payload = (
        '{"type":"FeatureCollection","features":['
        '{"type":"Feature","properties":{"a":"first"},'
        '"geometry":{"type":"Point","coordinates":[0,0]}},'
        + (' ' * 42000)
        + '{"type":"Feature","properties":{"a":"small","only_in_f2":99},'
        '"geometry":{"type":"Point","coordinates":[1,1]}}]}'
    )
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_first_pass/') as tmpdir:
      filepath = f'{tmpdir}/chunked.json'
      gdal.FileFromMemBuffer(filepath, payload)
      for opt_name, opt_val in (
          ('OGR_GEOJSON_MAX_BYTES_FIRST_PASS', '40000'),
          ('OGR_GEOJSON_MAX_FEATURES_FIRST_PASS', '1'),
      ):
        with self.subTest(option=opt_name):
          with (
              gdal.config_option(opt_name, opt_val),
              gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds,
          ):
            lyr = ds.GetLayer(0)
            self.assertEqual(lyr.GetFeatureCount(force=False), -1)
            self.assertEqual(lyr.GetLayerDefn().GetFieldIndex('only_in_f2'), -1)
            self.assertEqual(lyr.GetFeatureCount(force=True), 2)

  def test_updatable_layer_delete_alter_reorder_fields_and_features(
      self,
  ) -> None:
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_upd_ops/') as tmpdir:
      filepath = f'{tmpdir}/editable.json'
      gdal.FileFromMemBuffer(
          filepath,
          json.dumps({
              'type': 'FeatureCollection',
              'features': [
                  {
                      'type': 'Feature',
                      'properties': {'a': 'v1', 'b': 10, 'c': 'drop'},
                      'geometry': {'type': 'Point', 'coordinates': [1, 2]},
                  },
                  {
                      'type': 'Feature',
                      'properties': {'a': 'v2', 'b': 20, 'c': 'keep'},
                      'geometry': {'type': 'Point', 'coordinates': [3, 4]},
                  },
              ],
          }),
      )
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.DeleteFeature(0), ogr.OGRERR_NONE)
        self.assertEqual(
            lyr.AlterFieldDefn(
                0,
                ogr.FieldDefn('a_renamed', ogr.OFTString),
                ogr.ALTER_NAME_FLAG,
            ),
            ogr.OGRERR_NONE,
        )
        self.assertEqual(lyr.DeleteField(2), ogr.OGRERR_NONE)
        self.assertEqual(lyr.ReorderFields([1, 0]), ogr.OGRERR_NONE)

      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        lyr = ds.GetLayer(0)
        defn = lyr.GetLayerDefn()
        self.assertEqual(defn.GetFieldCount(), 2)
        self.assertEqual(defn.GetFieldDefn(0).GetName(), 'b')
        self.assertEqual(defn.GetFieldDefn(1).GetName(), 'a_renamed')
        self.assertEqual(lyr.GetFeatureCount(), 1)
        feat = lyr.GetNextFeature()
        self.assertEqual(feat['b'], 20)
        self.assertEqual(feat['a_renamed'], 'v2')

  def test_id_type_auto_lco(self) -> None:
    poly_path = ogr_util.GetTestFilePath('shape/poly/poly.shp')
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_id_auto/') as tmpdir:
      int_id_path = f'{tmpdir}/auto_int.json'
      with gdal.VectorTranslate(
          int_id_path,
          poly_path,
          format='GeoJSON',
          layerCreationOptions=['ID_FIELD=EAS_ID', 'ID_TYPE=AUTO'],
          limit=1,
      ) as _:
        pass
      int_json = json.loads(
          gcore_util.vsi_read_file_as_string(int_id_path, max_size=10000)
      )
      self.assertEqual(int_json['features'][0]['id'], 168)

      str_id_path = f'{tmpdir}/auto_str.json'
      with gdal.VectorTranslate(
          str_id_path,
          poly_path,
          format='GeoJSON',
          layerCreationOptions=['ID_FIELD=PRFEDEA', 'ID_TYPE=AUTO'],
          limit=1,
      ) as _:
        pass
      str_json = json.loads(
          gcore_util.vsi_read_file_as_string(str_id_path, max_size=10000)
      )
      self.assertEqual(str_json['features'][0]['id'], '35043411')

  @parameterized.named_parameters(
      {'testcase_name': 'jsonp_wrapper', 'prefix': 'jsonp'},
      {'testcase_name': 'loadgeojson_wrapper', 'prefix': 'loadGeoJSON'},
  )
  def test_jsonp_callback_wrappers(self, prefix: str) -> None:
    payload = (
        f'{prefix}('
        + json.dumps({
            'type': 'FeatureCollection',
            'features': [{
                'type': 'Feature',
                'properties': {'k': 'v'},
                'geometry': {'type': 'Point', 'coordinates': [2, 49]},
            }],
        })
        + ')'
    )
    with gcore_util.VsimemCleanupDir(
        f'/vsimem/{self._testMethodName}/'
    ) as tmpdir:
      filepath = f'{tmpdir}/wrapped.json'
      gdal.FileFromMemBuffer(filepath, payload)
      with gdal.OpenEx(filepath, gdal.OF_VECTOR | gdal.OF_READONLY) as ds:
        self.assertEqual(ds.GetDriver().GetName(), 'GeoJSON')
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self.assertEqual(lyr.GetNextFeature()['k'], 'v')

  def test_esri_feature_service_paging_disabled(self) -> None:
    with gcore_util.VsimemCleanupDir('/vsimem/geojson_no_paging/') as tmpdir:
      base_url = f'{tmpdir}/FeatureServer/0/query'
      gdal.FileFromMemBuffer(
          f'{base_url}?f=json',
          json.dumps({
              'objectIdFieldName': 'OBJECTID',
              'fields': [{'name': 'OBJECTID', 'type': 'esriFieldTypeOID'}],
              'geometryType': 'esriGeometryPoint',
              'exceededTransferLimit': True,
              'features': [{
                  'attributes': {'OBJECTID': 1},
                  'geometry': {'x': 2, 'y': 49},
              }],
          }),
      )
      gdal.FileFromMemBuffer(
          f'{base_url}?f=json&resultOffset=1',
          json.dumps({
              'objectIdFieldName': 'OBJECTID',
              'fields': [{'name': 'OBJECTID', 'type': 'esriFieldTypeOID'}],
              'geometryType': 'esriGeometryPoint',
              'exceededTransferLimit': False,
              'features': [{
                  'attributes': {'OBJECTID': 2},
                  'geometry': {'x': 3, 'y': 50},
              }],
          }),
      )
      with gdal.OpenEx(
          f'{base_url}?f=json',
          gdal.OF_VECTOR | gdal.OF_READONLY,
          open_options=['FEATURE_SERVER_PAGING=NO'],
      ) as ds:
        lyr = ds.GetLayer(0)
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self.assertEqual(lyr.GetNextFeature()['OBJECTID'], 1)


if __name__ == '__main__':
  googletest.main()
