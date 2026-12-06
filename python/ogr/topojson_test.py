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

https://github.com/OSGeo/gdal/blob/master/autotest/ogr/ogr_topojson.py

Tests are numbered to match the autotest test when there is a match.

TODO(schwehr): Use the json module to convert python to json strings.
"""
from osgeo import gdal
from osgeo import ogr
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

DRIVER = ogr_util.TOPOJSON_DRIVER
EXT = '.geojson'

DEFAULT_LAYER_NAME = 'OGRGeoJSON'


def setUpModule():
  ogr_util.SetupTestEnv()


def CreateField(layer, name, field_type=ogr.OFTString):
  field_definition = ogr.FieldDefn(name, field_type)
  layer.CreateField(field_definition)
  field_definition.Destroy()


class OgrTopoJsonTest(ogr_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)

  def test25Topo1(self):
    filepath = ogr_util.GetTestFilePath('topojson1.topojson')
    src = self.CheckOpen(filepath)

    layer = src.GetLayer(0)
    self.assertEqual(layer.GetName(), 'a_layer')
    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature,
                              'LINESTRING (100 1000,110 1000,110 1100)')

    layer = src.GetLayer(1)
    self.assertEqual(layer.GetName(), 'TopoJSON')

    expected = [
        (None, None, 'POINT EMPTY'),
        (None, None, 'POINT EMPTY'),
        (None, None, 'POINT EMPTY'),
        (None, None, 'POINT (100 1010)'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None, None, 'LINESTRING EMPTY'),
        (None,
         None if int(gdal.VersionInfo()) < 2000000 else '0',
         'LINESTRING EMPTY'),
        (None, 'foo', 'LINESTRING EMPTY'),
        ('1', None, 'LINESTRING (100 1000,110 1000,110 1100)'),
        ('2', None, 'LINESTRING (110 1100,110 1000,100 1000)'),
        (None, None, 'POLYGON EMPTY'),
        (None, None, 'POLYGON EMPTY'),
        (None, None, 'POLYGON EMPTY'),
        (None, None, 'POLYGON ((100 1000,110 1000,110 1100,100 1100,100 1000),'
          + '(101 1010,101 1090,109 1090,109 1010,101 1010))'),
        (None, None, 'POLYGON ((110 1100,110 1000,100 1000,100 1100,110 1100),'
          + '(101 1010,109 1010,109 1090,101 1090,101 1010))'),
        (None, None, 'MULTIPOINT EMPTY'),
        (None, None, 'MULTIPOINT EMPTY'),
        (None, None, 'MULTIPOINT EMPTY'),
        (None, None, 'MULTIPOINT EMPTY'),
        (None, None, 'MULTIPOINT (100 1010,101 1020)'),
        (None, None, 'MULTIPOLYGON EMPTY'),
        (None, None, 'MULTIPOLYGON EMPTY'),
        (None, None, 'MULTIPOLYGON EMPTY'),
        (None, None, 'MULTIPOLYGON (((110 1100,110 1000,100 1000,100 1100,110 '
          + '1100)),((101 1010,109 1010,109 1090,101 1090,101 1010)))'),
        (None, None, 'MULTILINESTRING EMPTY'),
        (None, None, 'MULTILINESTRING EMPTY'),
        (None, None, 'MULTILINESTRING ((100 1000,110 1000,110 1100))'),
        (None, None, 'MULTILINESTRING ((100 1000,110 1000,110 1100,100 1100,'
          + '100 1000))'),
        (None, None, 'MULTILINESTRING ((100 1000,110 1000,110 1100,100 1100,'
         + '100 1000),(101 1010,101 1090,109 1090,109 1010,101 1010))'),
    ]
    self.assertEqual(layer.GetFeatureCount(), len(expected))
    for feature_num, feature in enumerate(ogr_util.Features(layer)):
      id_val, name, geom_str = expected[feature_num]
      self.assertEqual(feature.GetField('id'), id_val)
      self.assertEqual(feature.GetField('name'), name)
      self.assertEqual(feature.GetGeometryRef().ExportToWkt(), geom_str)

  def test25Topo2(self):
    filepath = ogr_util.GetTestFilePath('topojson2.topojson')
    src = self.CheckOpen(filepath)
    layer = src.GetLayer(0)
    self.assertEqual(layer.GetName(), 'a_layer')
    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature,
                              'LINESTRING (100 1000,110 1000,110 1100)')

    layer = src.GetLayer(1)
    self.assertEqual(layer.GetName(), 'TopoJSON')
    feature = layer.GetNextFeature()
    self.CheckFeatureGeometry(feature,
                              'LINESTRING (100 1000,110 1000,110 1100)')

  # TODO: b/335317901 - test_ogr_topojson_objects_is_array
  # TODO: b/335317901 - test_ogr_topojson_objects_is_dict
  # TODO: b/335317901 - test_ogr_topojson_no_transform
  # TODO: b/335317901 - test_ogr_topojson_force_opening
  # TODO: b/335317901 - test_ogr_topojson_force_opening_url


if __name__ == '__main__':
  googletest.main()
