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
# Copyright (c) 2009-2014, Even Rouault <even dot rouault at mines-paris . org>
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

https://github.com/OSGeo/gdal/blob/master/autotest/ogr/ogr_esrijson.py

Tests are numbered to match the autotest test when there is a match.
"""

import json
from osgeo import gdal
from osgeo import ogr
from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

DRIVER = ogr_util.ESRIJSON_DRIVER
EXT = '.geojson'

DEFAULT_LAYER_NAME = 'OGRGeoJSON'


def setUpModule():
  ogr_util.SetupTestEnv()


def CreateField(layer, name, field_type=ogr.OFTString):
  field_definition = ogr.FieldDefn(name, field_type)
  layer.CreateField(field_definition)
  field_definition.Destroy()


@ogr_util.SkipIfDriverMissing(DRIVER)
class OgrEsriJsonTest(ogr_util.DriverTestCase, parameterized.TestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)

  def test16EsriPointFile(self):
    filepath = ogr_util.GetTestFilePath('esripoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName('OGRGeoJSON')
    self.assertIsNotNone(layer)
    self.CheckLayer(layer, 'OGRGeoJSON', 1, ogr.wkbPoint, 4, (2, 2, 49, 49))

    self.assertEqual(
        int(layer.GetSpatialRef().GetAuthorityCode('GEOGCS')), 4326
    )

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt('POINT(2 49)')

    self.CheckFeatureGeometry(feature, geom)

    self.assertEqual(feature.GetFID(), 1)
    self.assertEqual(feature.GetFieldAsInteger('fooInt'), 2)
    self.assertEqual(feature.GetFieldAsDouble('fooDouble'), 3.4)
    self.assertEqual(feature.GetFieldAsString('fooString'), '56')

  def test17EsriLinestring(self):
    filepath = ogr_util.GetTestFilePath('esrilinestring.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbLineString, 0, (2, 3, 49, 50)
    )

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt('LINESTRING (2 49,3 50)')
    self.CheckFeatureGeometry(feature, geom)

    self.assertEqual(feature.GetFID(), 0)

  def test18EsriPolygon(self):
    filepath = ogr_util.GetTestFilePath('esripolygon.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbPolygon, 0, (-3, 3, 49, 50)
    )

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt(
        'MULTIPOLYGON (((2 49,2 50,3 50,3 49,2 49),'
        '(2.1 49.1,2.1 49.9,2.9 49.9,2.9 49.1,2.1 49.1)),'
        '((-2 49,-2 50,-3 50,-3 49,-2 49)))'
    )
    self.CheckFeatureGeometry(feature, geom)

  def test19EsriMultiPoint(self):
    filepath = ogr_util.GetTestFilePath('esrimultipoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbMultiPoint, 4, (2, 3, 49, 50)
    )

    feature = layer.GetNextFeature()
    geom = ogr.CreateGeometryFromWkt('MULTIPOINT (2 49,3 50)')
    self.CheckFeatureGeometry(feature, geom)

  def test28EsriPointWithZ(self):
    filepath = ogr_util.GetTestFilePath('esrizpoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbPoint, 4, (2, 2, 49, 49, 1, 1)
    )

    self.assertEqual(
        int(layer.GetSpatialRef().GetAuthorityCode('GEOGCS')), 4326
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature, 'POINT(2 49 1)')

    if int(gdal.VersionInfo()) >= 2000000:
      self.assertEqual(feature.GetFID(), 1)
    self.assertEqual(feature.GetFieldAsInteger('fooInt'), 2)
    self.assertEqual(feature.GetFieldAsDouble('fooDouble'), 3.4)
    self.assertEqual(feature.GetFieldAsString('fooString'), '56')

  def test29EsriLineStringWithZ(self):
    filepath = ogr_util.GetTestFilePath('esrizlinestring.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbLineString, 0, (2, 3, 49, 50, 1, 2)
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature, 'LINESTRING (2 49 1,3 50 2)')

  def test30EsriMultiPointWithZ(self):
    filepath = ogr_util.GetTestFilePath('esrizmultipoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbMultiPoint, 4, (2, 3, 49, 50, 1, 2)
    )

    self.assertEqual(
        int(layer.GetSpatialRef().GetAuthorityCode('GEOGCS')), 4326
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature, 'MULTIPOINT (2 49 1,3 50 2)')

  def test31EsriPolygonWithZ(self):
    filepath = ogr_util.GetTestFilePath('esrizpolygon.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbPolygon, 0, (2, 3, 49, 50, 1, 4)
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(
        feature, 'POLYGON ((2 49 1,2 50 2,3 50 3,3 49 4,2 49 1))'
    )

  def test32EsriMultiPointWithM_WithoutZ(self):
    filepath = ogr_util.GetTestFilePath('esrihasmnozmultipoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbMultiPoint, 4, (2, 3, 49, 50)
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature, 'MULTIPOINT (2 49,3 50)')

  def test33EsriMultiPointWithHasZ_WithoutZ(self):
    filepath = ogr_util.GetTestFilePath('esriinvalidhaszmultipoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbMultiPoint, 4, (2, 3, 49, 50)
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature, 'MULTIPOINT (2 49,3 50)')

  def test34EsriMultiPointWithoutHasZWithZWithMWithHasM(self):
    filepath = ogr_util.GetTestFilePath('esrizmmultipoint.json')
    src = self.CheckOpen(filepath)
    self.assertEqual(src.GetLayerCount(), 1)

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)
    self.assertIsNotNone(layer)
    self.CheckLayer(
        layer, DEFAULT_LAYER_NAME, 1, ogr.wkbMultiPoint, 4, (2, 3, 49, 50)
    )

    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature, 'MULTIPOINT (2 49 1,3 50 2)')

  def test37Boolean(self):
    src = ogr.Open(
        json.dumps({
            'type': 'FeatureCollection',
            'features': [
                {
                    'type': 'Feature',
                    'properties': {
                        'bool': False,
                        'not_bool': False,
                        'bool_list': [False, True],
                        'notbool_list': [False, 3],
                    },
                    'geometry': None,
                },
                {
                    'type': 'Feature',
                    'properties': {
                        'bool': True,
                        'not_bool': 2,
                        'bool_list': [True],
                    },
                    'geometry': None,
                },
            ],
        })
    )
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
        feature_defn.GetFieldDefn(bool_list_defn).GetType(), ogr.OFTIntegerList
    )
    self.assertEqual(
        feature_defn.GetFieldDefn(bool_list_defn).GetSubType(), ogr.OFSTBoolean
    )

    not_bool_list_defn = feature_defn.GetFieldIndex('notbool_list')
    self.assertEqual(
        feature_defn.GetFieldDefn(not_bool_list_defn).GetSubType(), ogr.OFSTNone
    )

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('bool'), 0)
    self.assertEqual(feature.GetField('bool_list'), [0, 1])

    filepath = '/vsimem/ogr_geojson_37.json'
    with gcore_util.GdalUnlinkWhenDone(filepath):
      with self.driver.CreateDataSource(filepath) as dst:
        layer = dst.CreateLayer('test')
        for i in range(feature_defn.GetFieldCount()):
          layer.CreateField(feature_defn.GetFieldDefn(i))
        dst_feature = ogr.Feature(layer.GetLayerDefn())
        dst_feature.SetFrom(feature)
        layer.CreateFeature(dst_feature)

      data = gcore_util.vsi_read_file_as_string(filepath, max_size=10000)

    self.assertIn(
        '"bool": false, "not_bool": 0, "bool_list": [ false, true ], '
        '"notbool_list": [ 0, 3 ]',
        data,
    )

  def test38DateTimeTypes(self):
    src = ogr.Open(
        json.dumps({
            'type': 'FeatureCollection',
            'features': [
                {
                    'type': 'Feature',
                    'properties': {
                        'dt': '2014-11-20 12:34:56+0100',
                        'dt2': '2014/11/20',
                        'date': '2014/11/20',
                        'time': '12:34:56',
                        'no_dt': '2014-11-20 12:34:56+0100',
                        'no_dt2': '2014-11-20 12:34:56+0100',
                    },
                    'geometry': None,
                },
                {
                    'type': 'Feature',
                    'properties': {
                        'dt': '2014/11/20',
                        'dt2': '2014/11/20T12:34:56Z',
                        'date': '2014-11-20',
                        'time': '12:34:56',
                        'no_dt': 'foo',
                        'no_dt2': 1,
                    },
                    'geometry': None,
                },
            ],
        })
    )

    layer = src.GetLayer(0)
    feature_defn = layer.GetLayerDefn()

    self.assertEqual(
        feature_defn.GetFieldDefn(feature_defn.GetFieldIndex('dt')).GetType(),
        ogr.OFTDateTime,
    )
    self.assertEqual(
        feature_defn.GetFieldDefn(feature_defn.GetFieldIndex('dt2')).GetType(),
        ogr.OFTDateTime,
    )
    self.assertEqual(
        feature_defn.GetFieldDefn(feature_defn.GetFieldIndex('date')).GetType(),
        ogr.OFTDate,
    )
    self.assertEqual(
        feature_defn.GetFieldDefn(feature_defn.GetFieldIndex('time')).GetType(),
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

  def test39TopObjectLevel(self):
    src = ogr.Open(
        json.dumps({
            'type': 'FeatureCollection',
            'features': [
                {
                    'type': 'Feature',
                    'id': 'foo',
                    'properties': {'bar': 'baz'},
                    'geometry': None,
                },
            ],
        })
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
        json.dumps({
            'type': 'FeatureCollection',
            'features': [
                {
                    'type': 'Feature',
                    'id': 'foo',
                    'properties': {'id': 6},
                    'geometry': None,
                },
            ],
        })
    )
    layer = src.GetLayer(0)
    feature_defn = layer.GetLayerDefn()
    self.assertEqual(feature_defn.GetFieldDefn(0).GetName(), 'id')
    self.assertEqual(feature_defn.GetFieldDefn(0).GetType(), ogr.OFTInteger)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('id'), 6)

  def test39TopObjectLevelPropertiesIdHasPrecedencePart2(self):
    ds = ogr.Open(
        json.dumps({
            'type': 'FeatureCollection',
            'features': [
                {
                    'type': 'Feature',
                    'id': 'foo',
                    'properties': {'id': 'baz'},
                    'geometry': None,
                },
            ],
        })
    )
    layer = ds.GetLayer(0)
    feature_defn = layer.GetLayerDefn()
    self.assertEqual(feature_defn.GetFieldDefn(0).GetName(), 'id')
    self.assertEqual(feature_defn.GetFieldDefn(0).GetType(), ogr.OFTString)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetField('id'), 'baz')

  def test40NestedAttributes(self):
    src = gdal.OpenEx(
        json.dumps({
            'type': 'FeatureCollection',
            'features': [
                {
                    'type': 'Feature',
                    'geometry': {'type': 'Point', 'coordinates': [2, 49]},
                    'properties': {
                        'a_property': 1,
                        'some_object': {'a_property': 1, 'another_property': 2},
                    },
                },
                {
                    'type': 'Feature',
                    'geometry': {'type': 'Point', 'coordinates': [2, 49]},
                    'properties': {
                        'a_property': 'foo',
                        'some_object': {
                            'a_property': 1,
                            'another_property': 2.34,
                        },
                    },
                },
            ],
        }),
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

  @parameterized.parameters(
      ('',),
      ('ESRIJSON:',),
  )
  def test42EsriFeatureServiceScrolling(self, prefix):
    result_offset_0 = json.dumps({
        'type': 'FeatureCollection',
        'properties': {'exceededTransferLimit': True},
        'features': [{
            'type': 'Feature',
            'geometry': {'type': 'Point', 'coordinates': [2, 49]},
            'properties': {
                'id': 1,
                'a_property': 1,
            },
        }],
    })

    basepath = '/vsimem/esrijson/test.json'
    limit_1 = '?resultRecordCount=1'
    limit_10 = '?resultRecordCount=10'
    offset_0 = '&resultOffset=0'
    offset_1 = '&resultOffset=1'

    # Test 1: resultRecordCount=1
    filepath = basepath + limit_1
    gdal.FileFromMemBuffer(filepath, result_offset_0)
    src = ogr.Open(filepath)
    with gcore_util.GdalUnlinkWhenDone(filepath):
      layer = src.GetLayer(0)
      feature = layer.GetNextFeature()
      self.assertIsNotNone(feature)
      self.assertEqual(feature.GetFID(), 1)
      self.assertIsNone(layer.GetNextFeature())

    # Test 2: resultRecordCount=10 (exceededTransferLimit: true)
    filepath = basepath + limit_10
    gdal.FileFromMemBuffer(filepath, result_offset_0)
    src = ogr.Open(filepath)
    with gcore_util.GdalUnlinkWhenDone(filepath):
      layer = src.GetLayer(0)
      feature = layer.GetNextFeature()
      self.assertIsNotNone(feature)
      self.assertEqual(feature.GetFID(), 1)
      feature = layer.GetNextFeature()
      self.assertIsNone(feature)

    # Test 3: Scrolling with resultOffset
    gdal.FileFromMemBuffer(basepath + '?', result_offset_0)
    gdal.FileFromMemBuffer(basepath + limit_1 + offset_0, result_offset_0)
    src = ogr.Open(basepath + '?')
    with gcore_util.GdalUnlinkWhenDone(basepath + '?'):
      with gcore_util.GdalUnlinkWhenDone(basepath + limit_1 + offset_0):
        layer = src.GetLayer(0)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 1)
        feature = layer.GetNextFeature()
        self.assertIsNone(feature)
        layer.ResetReading()
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 1)

        result_offset_1 = json.dumps({
            'type': 'FeatureCollection',
            'features': [{
                'type': 'Feature',
                'geometry': {'type': 'Point', 'coordinates': [2, 49]},
                'properties': {
                    'id': 2,
                    'a_property': 1,
                },
            }],
        })
        gdal.FileFromMemBuffer(basepath + limit_1 + offset_1, result_offset_1)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 2)
        feature = layer.GetNextFeature()
        self.assertIsNone(feature)

        fc = layer.GetFeatureCount()
        self.assertEqual(fc, 2)

        gdal.FileFromMemBuffer(
            basepath + '?returnCountOnly=true',
            json.dumps({'count': 123456}),
        )
        fc = layer.GetFeatureCount()
        self.assertEqual(fc, 123456)

        extent = layer.GetExtent()
        self.assertEqual(extent, (2, 2, 49, 49))

        gdal.FileFromMemBuffer(
            basepath + '?returnExtentOnly=true&f=geojson',
            json.dumps({
                'type': 'FeatureCollection',
                'bbox': [1, 2, 3, 4],
                'features': [],
            }),
        )
        extent = layer.GetExtent()
        self.assertEqual(extent, (1.0, 3.0, 2.0, 4.0))

        self.assertTrue(layer.TestCapability(ogr.OLCFastFeatureCount))
        self.assertFalse(layer.TestCapability(ogr.OLCFastGetExtent))
        self.assertFalse(layer.TestCapability('foo'))

    # Test scrolling with ESRI json format
    result_offset_0_esri = json.dumps({
        'objectIdFieldName': 'objectid',
        'geometryType': 'esriGeometryPoint',
        'fields': [
            {
                'name': 'objectid',
                'alias': 'Object ID',
                'type': 'esriFieldTypeOID',
            },
        ],
        'features': [
            {
                'geometry': {'x': 2, 'y': 49, 'z': 1},
                'attributes': {'objectid': 1},
            },
        ],
        'exceededTransferLimit': True,
    })

    result_offset_1_esri = json.dumps({
        'objectIdFieldName': 'objectid',
        'geometryType': 'esriGeometryPoint',
        'fields': [
            {
                'name': 'objectid',
                'alias': 'Object ID',
                'type': 'esriFieldTypeOID',
            },
        ],
        'features': [
            {
                'geometry': None,
                'attributes': {'objectid': 20},
            },
        ],
    })

    gdal.FileFromMemBuffer(basepath + limit_1, result_offset_0_esri)
    gdal.FileFromMemBuffer(basepath + limit_1 + offset_1, result_offset_1_esri)
    src = ogr.Open(prefix + basepath + limit_1)
    with gcore_util.GdalUnlinkWhenDone(basepath + limit_1):
      with gcore_util.GdalUnlinkWhenDone(basepath + limit_1 + offset_1):
        layer = src.GetLayer(0)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 1)
        feature = layer.GetNextFeature()
        self.assertIsNotNone(feature)
        self.assertEqual(feature.GetFID(), 20)

  def test43FeatureWithoutGeometry(self):
    src = ogr.Open(
        json.dumps({
            'type': 'FeatureCollection',
            'features': [{'type': 'Feature', 'properties': {'foo': 'bar'}}],
        })
    )

    layer = src.GetLayerByName(DEFAULT_LAYER_NAME)

    feature = layer.GetNextFeature()
    self.assertEqual(feature.GetFieldAsString('foo'), 'bar')


if __name__ == '__main__':
  googletest.main()
