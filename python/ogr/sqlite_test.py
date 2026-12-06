# Copyright 2017 Google LLC. All Rights Reserved.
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
# Copyright (c) 2008-2014, Even Rouault <even dot rouault at spatialys.com>
#
# SPDX-License-Identifier: MIT

"""Tests OGR SQLite vector driver functionality.

Format is described here:
  https://gdal.org/en/latest/drivers/vector/sqlite.html

Rewrite of:
  https://github.com/OSGeo/gdal/blob/master/autotest/ogr/ogr_sqlite.py
"""

from collections.abc import Iterator, Sequence
import contextlib
import os
import pathlib
import shutil
import sqlite3
from typing import Any

from osgeo import gdal
from osgeo import ogr
from osgeo import osr

from google3.testing.pybase import googletest
from google3.testing.pybase import parameterized
from google3.third_party.gdal.autotest2.python import gdaltest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

DRIVER = ogr_util.SQLITE_DRIVER
EXT = '.sqlite3'

_POLY_SHP_PATH = 'shape/poly/poly.shp'

_WKT_TEST_GEOMETRIES = (
    (
        'point_10',
        '10',
        'POINT (1.001213526586071 6.998531214354443)',
    ),
    (
        'multilinestring_2',
        '2',
        (
            'MULTILINESTRING ('
            '(5.001213487354107 2.998531323406496,'
            '5.001213487004861 1.998531325356453),'
            '(5.001213487004861 1.998531325356453,'
            '5.001213486772031 0.998531326316879),'
            '(3.001213506038766 1.998531273566186,'
            '5.001213487004861 1.998531325356453),'
            '(5.001213487004861 1.998531325356453,'
            '6.001213477458805 1.998531351098791))'
        ),
    ),
    (
        'multipoint_1',
        '1',
        (
            'MULTIPOINT ('
            '7.00121346837841 2.998531375167659,'
            '8.001213458890561 2.998531401259243,'
            '7.001213468029164 1.998531376986648)'
        ),
    ),
    (
        'geometrycollection_3d_1',
        '3d_1',
        (
            'GEOMETRYCOLLECTION ('
            'POINT (5.00121349 9.99853131 1),'
            'POINT (5.00121349 7.99853132 2),'
            'LINESTRING (3.00121351 8.99853126 3,4.00121350 9.99853129 2,'
            '5.00121349 8.99853131 1,4.00121350 7.99853129 1),'
            'POLYGON ((4.00121350 7.99853129 2,4.00121350 8.99853129,'
            '3.00121351 8.99853126,2.00121352 8.99853124,'
            '2.00121352 7.99853124)))'
        ),
    ),
    (
        'multipolygon_4',
        '4',
        (
            'MULTIPOLYGON ('
            '((10.0012134398567 2.99853145316592,'
            '10.001213439391 1.99853145478119,'
            '11.0012134299031 1.99853148052352,'
            '11.0012134303688 2.99853147896647)),'
            '((10.0012134398567 2.99853145316592,'
            '10.0012134400313 3.99853145200177,'
            '9.00121344957734 3.99853142627398,'
            '9.0012134493445 2.99853142749635)))'
        ),
    ),
    (
        'linestring_5',
        '5',
        (
            'LINESTRING (.001213534618728 1.998531195873511,'
            '1.00121352536371 2.998531220131554,'
            '1.00121352635324 5.998531215489493)'
        ),
    ),
    (
        'polygon_6',
        '6',
        (
            'POLYGON ((3.001213507319335 5.998531267236103,'
            '5.00121348828543 5.998531318837195,'
            '5.001213488576468 6.99853131796408,'
            '3.001213507552166 6.998531266246573))'
        ),
    ),
)

_SPATIALITE_BLOB_GEOMETRIES = (
    'POINT (0 1)',
    'MULTIPOINT EMPTY',
    'MULTIPOINT ((0 1),(2 3))',
    'LINESTRING EMPTY',
    'LINESTRING (1 2,3 4)',
    'MULTILINESTRING EMPTY',
    'MULTILINESTRING ((1 2,3 4),(5 6,7 8))',
    'POLYGON EMPTY',
    'POLYGON ((1 2,3 4))',
    'POLYGON ((1 2,3 4),(5 6,7 8))',
    'MULTIPOLYGON EMPTY',
    'MULTIPOLYGON (((1 2,3 4)),((5 6,7 8)))',
    'GEOMETRYCOLLECTION EMPTY',
    'GEOMETRYCOLLECTION (POLYGON ((1 2,3 4)),POLYGON ((5 6,7 8)))',
    'GEOMETRYCOLLECTION (POLYGON ((1 2,3 4)),POINT (0 1))',
)

# Subset of upstream test_ogr_spatialite_5 geometries for FORMAT=SPATIALITE
# without HAVE_SPATIALITE: m_bSpatialite2D is true (version < 2.4.0), so Z
# coordinates and POINT M/ZM downgrade to 2D. Non-point M/ZM LineStrings and
# Polygons are excluded.
# TODO(b/587880662): File upstream bug — ExportSpatiaLiteGeometryInternal
# (ogrsqlitelayer.cpp:3279) omits !bSpatialite2D before IsMeasured(), causing
# an 8 * nPoints heap-buffer-overflow when m_bSpatialite2D is true.
# https://github.com/OSGeo/gdal/pull/15555
# https://github.com/OSGeo/gdal/commit/900c99f51264ba6539a2af7e9f61b417769653a5
_SPATIALITE_NONLINE_M_GEOMETRIES = (
    'POINT (1 2)',
    'POINT Z (1 2 3)',
    'POINT M (1 2 3)',
    'POINT ZM (1 2 3 4)',
    'LINESTRING EMPTY',
    'LINESTRING (1 2)',
    'LINESTRING (1 2,3 4)',
    'LINESTRING (1 2,3 4,5 6)',
    'LINESTRING Z (1 2 3,4 5 6)',
    'LINESTRING Z (1 2 3,4 5 6,7 8 9)',
    'POLYGON EMPTY',
    'POLYGON ((1 2,1 3,2 3,2 2,1 2))',
    'POLYGON Z ((1 2 10,1 3 -10,2 3 20,2 2 -20,1 2 10))',
    (
        'POLYGON ((1 2,1 3,2 3,2 2,1 2),'
        '(1.25 2.25,1.25 2.75,1.75 2.75,1.75 2.25,1.25 2.25))'
    ),
    'MULTIPOINT EMPTY',
    'MULTIPOINT ((1 2),(3 4))',
    'MULTIPOINT Z ((1 2 3),(4 5 6))',
    'MULTILINESTRING EMPTY',
    'MULTILINESTRING ((1 2,3 4),(5 6,7 8))',
    'MULTILINESTRING Z ((1 2 3,4 5 6),(7 8 9,10 11 12))',
    'MULTIPOLYGON EMPTY',
    'MULTIPOLYGON (((1 2,1 3,2 3,2 2,1 2)),((-1 -2,-1 -3,-2 -3,-2 -2,-1 -2)))',
    (
        'MULTIPOLYGON (((1 2,1 3,2 3,2 2,1 2),'
        '(1.25 2.25,1.25 2.75,1.75 2.75,1.75 2.25,1.25 2.25)),'
        '((-1 -2,-1 -3,-2 -3,-2 -2,-1 -2)))'
    ),
    (
        'MULTIPOLYGON Z (((1 2 -4,1 3 -3,2 3 -3,2 2 -3,1 2 -6)),'
        '((-1 -2 0,-1 -3 0,-2 -3 0,-2 -2 0,-1 -2 0)))'
    ),
    'GEOMETRYCOLLECTION EMPTY',
    'GEOMETRYCOLLECTION (POINT (1 2))',
    'GEOMETRYCOLLECTION Z (POINT Z (1 2 3))',
    'GEOMETRYCOLLECTION (LINESTRING (1 2,3 4))',
    'GEOMETRYCOLLECTION Z (LINESTRING Z (1 2 3,4 5 6))',
    'GEOMETRYCOLLECTION (POLYGON ((1 2,1 3,2 3,2 2,1 2)))',
    'GEOMETRYCOLLECTION Z (POLYGON Z ((1 2 10,1 3 -10,2 3 20,2 2 -20,1 2 10)))',
    (
        'GEOMETRYCOLLECTION (POINT (1 2),LINESTRING (1 2,3 4),'
        'POLYGON ((1 2,1 3,2 3,2 2,1 2)))'
    ),
    (
        'GEOMETRYCOLLECTION Z (POINT Z (1 2 3),LINESTRING Z (1 2 3,4 5 6),'
        'POLYGON Z ((1 2 10,1 3 -10,2 3 20,2 2 -20,1 2 10)))'
    ),
)

_FGF_TEST_ROWS = (
    (1, "X'0100000000000000000000000000F03F0000000000000040'", 'POINT (1 2)'),
    (2, "X'020000000000000000000000'", 'LINESTRING EMPTY'),
    (
        3,
        (
            "X'020000000000000002000000000000000000F03F0000000000000040"
            "00000000000008400000000000001040'"
        ),
        'LINESTRING (1 2,3 4)',
    ),
    (4, "X'030000000000000000000000'", 'POLYGON EMPTY'),
    (
        5,
        (
            "X'03000000000000000200000002000000000000000000F03F0000000000000040"
            "0000000000000840000000000000104000000000'"
        ),
        'POLYGON ((1 2,3 4))',
    ),
    (6, "X'0700000000000000'", 'GEOMETRYCOLLECTION EMPTY'),
    (
        7,
        (
            "X'070000000200000003000000000000000200000002000000000000000000F03F"
            '00000000000000400000000000000840000000000000104000000000'
            '03000000000000000200000002000000000000000000F03F0000000000000040'
            "0000000000000840000000000000104000000000'"
        ),
        'GEOMETRYCOLLECTION (POLYGON ((1 2,3 4)),POLYGON ((1 2,3 4)))',
    ),
    (
        8,
        "X'0100000001000000000000000000F03F00000000000000400000000000000840'",
        'POINT (1 2 3)',
    ),
    # Invalid FGF blobs should deserialize as NULL geometry cleanly.
    (9, "X'0700000001000000'", None),
    (10, "X'060000000100000001'", None),
    (
        11,
        "X'06000000010000000100000000000000000000000000F03F0000000000000040'",
        None,
    ),
)

_TPOLY_FIELDS = (
    ('AREA', ogr.OFTReal),
    ('EAS_ID', ogr.OFTInteger),
    ('PRFEDEA', ogr.OFTString),
    ('BINCONTENT', ogr.OFTBinary),
    ('INT64', ogr.OFTInteger64),
)

_DEFAULT_SCHEMA_FIELD_TYPES = (
    (ogr.OFTString, ogr.OFSTNone),
    (ogr.OFTInteger, ogr.OFSTNone),
    (ogr.OFTReal, ogr.OFSTNone),
    (ogr.OFTInteger, ogr.OFSTNone),
    (ogr.OFTString, ogr.OFSTNone),
    (ogr.OFTString, ogr.OFSTNone),
    (ogr.OFTString, ogr.OFSTNone),
    (ogr.OFTString, ogr.OFSTNone),
)


@contextlib.contextmanager
def _attribute_filter(layer: ogr.Layer, query: str) -> Iterator[None]:
  layer.SetAttributeFilter(query)
  try:
    yield
  finally:
    layer.SetAttributeFilter(None)


@contextlib.contextmanager
def _spatial_filter(layer: ogr.Layer, *args: Any) -> Iterator[None]:
  if len(args) == 1:
    geom = (
        ogr.CreateGeometryFromWkt(args[0])
        if isinstance(args[0], str)
        else args[0]
    )
    layer.SetSpatialFilter(geom)
  elif len(args) == 4:
    layer.SetSpatialFilterRect(*args)
  else:
    raise ValueError(f'Unexpected spatial filter args: {args!r}')
  try:
    yield
  finally:
    layer.SetSpatialFilter(None)


def _quick_create_fields(
    layer: ogr.Layer, fields: Sequence[tuple[str, int]]
) -> None:
  for name, field_type in fields:
    layer.CreateField(ogr.FieldDefn(name, field_type))


def _load_poly_records() -> list[tuple[float, int, str, ogr.Geometry]]:
  """Loads features from poly.shp as owned tuples of fields and cloned geom."""
  poly_path = ogr_util.GetTestFilePath(_POLY_SHP_PATH)
  records: list[tuple[float, int, str, ogr.Geometry]] = []
  with gdal.OpenEx(poly_path, gdal.OF_VECTOR | gdal.OF_READONLY) as shp_ds:
    shp_lyr = shp_ds.GetLayer(0)
    for feat in shp_lyr:
      geom = feat.GetGeometryRef()
      if geom is None:
        raise AssertionError('Expected geometry in poly.shp feature')
      records.append((
          feat.GetField('AREA'),
          feat.GetField('EAS_ID'),
          feat.GetField('PRFEDEA'),
          geom.Clone(),
      ))
  return records


def _format_sql_literal(value: Any) -> str:
  if value is None:
    return 'NULL'
  if isinstance(value, str):
    return "'" + value.replace("'", "''") + "'"
  return str(value)


def _get_field_names(layer: ogr.Layer) -> list[str]:
  defn = layer.GetLayerDefn()
  return [defn.GetFieldDefn(i).GetName() for i in range(defn.GetFieldCount())]


class SqliteTest(parameterized.TestCase, gdaltest.TestCase):

  def setUp(self) -> None:
    super().setUp()
    self.enter_context(gdal.ExceptionMgr())
    self.enter_context(ogr.ExceptionMgr())
    self.enter_context(osr.ExceptionMgr())
    driver = gdal.GetDriverByName(DRIVER)
    if driver is None:
      self.fail(f'Missing OGR driver: {DRIVER}')
    self.driver: gdal.Driver = driver
    self.tmp_dir = pathlib.Path(self.create_tempdir().full_path)
    self.enter_context(
        gdal.config_options({
            'OGR_SQLITE_SYNCHRONOUS': 'OFF',
            'CPL_TMPDIR': str(self.tmp_dir),
        })
    )
    vsi_dir = self.enter_context(
        gcore_util.VsimemCleanupDir(
            f'/vsimem/sqlite_test/{self._testMethodName}'
        )
    )
    self.vsimem_dir = pathlib.PurePosixPath(vsi_dir)
    self.assertEqual(gdal.MkdirRecursive(str(self.vsimem_dir), 0o755), 0)

  def _reopen(
      self,
      path: str | os.PathLike[str],
      *,
      update: bool = False,
      open_options: Sequence[str] | None = None,
  ) -> gdal.Dataset:
    flags = gdal.OF_VECTOR | (gdal.OF_UPDATE if update else gdal.OF_READONLY)
    return gdal.OpenEx(
        str(path),
        flags,
        allowed_drivers=[DRIVER],
        open_options=list(open_options or ()),
    )

  def _query_scalar(self, ds: gdal.Dataset, sql: str) -> Any:
    with ds.ExecuteSQL(sql) as sql_lyr:
      self.assertIsNotNone(sql_lyr)
      feat = sql_lyr.GetNextFeature()
      self.assertIsNotNone(feat)
      return feat.GetField(0)

  def _assert_geometry_equal(
      self,
      actual: ogr.Geometry | None,
      expected: ogr.Geometry | str | None,
      max_error: float = 1e-4,
  ) -> None:
    expected_geom = (
        ogr.CreateGeometryFromWkt(expected)
        if isinstance(expected, str)
        else expected
    )
    if expected_geom is None:
      self.assertIsNone(actual)
      return
    self.assertIsNotNone(actual)
    assert actual is not None
    self.assertEqual(actual.GetGeometryName(), expected_geom.GetGeometryName())
    self.assertEqual(actual.Is3D(), expected_geom.Is3D())
    self.assertEqual(actual.IsMeasured(), expected_geom.IsMeasured())
    self.assertEqual(
        actual.CoordinateDimension(), expected_geom.CoordinateDimension()
    )
    self.assertEqual(actual.IsEmpty(), expected_geom.IsEmpty())
    self.assertEqual(
        actual.GetGeometryCount(), expected_geom.GetGeometryCount()
    )
    self.assertEqual(actual.GetPointCount(), expected_geom.GetPointCount())
    if actual.GetGeometryCount() > 0:
      for idx in range(actual.GetGeometryCount()):
        self._assert_geometry_equal(
            actual.GetGeometryRef(idx),
            expected_geom.GetGeometryRef(idx),
            max_error=max_error,
        )
    else:
      for idx in range(actual.GetPointCount()):
        self.assertAlmostEqual(
            actual.GetX(idx), expected_geom.GetX(idx), delta=max_error
        )
        self.assertAlmostEqual(
            actual.GetY(idx), expected_geom.GetY(idx), delta=max_error
        )
        self.assertAlmostEqual(
            actual.GetZ(idx), expected_geom.GetZ(idx), delta=max_error
        )
        if expected_geom.IsMeasured() or actual.IsMeasured():
          self.assertAlmostEqual(
              actual.GetM(idx), expected_geom.GetM(idx), delta=max_error
          )

  def _assert_field_values(
      self, layer: ogr.Layer, field_name: str, expected: Sequence[Any]
  ) -> None:
    field_idx = layer.GetLayerDefn().GetFieldIndex(field_name)
    self.assertGreaterEqual(field_idx, 0)
    layer.ResetReading()
    actual = [feat.GetField(field_idx) for feat in layer]
    self.assertEqual(actual, list(expected))

  def _populate_tpoly(
      self, ds: gdal.Dataset
  ) -> list[tuple[float, int, str, ogr.Geometry]]:
    records = _load_poly_records()
    lyr = ds.CreateLayer('tpoly')
    self.assertEqual(lyr.GetDataset().GetDescription(), ds.GetDescription())
    _quick_create_fields(lyr, _TPOLY_FIELDS)
    bool_defn = ogr.FieldDefn('fld_boolean', ogr.OFTInteger)
    bool_defn.SetSubType(ogr.OFSTBoolean)
    lyr.CreateField(bool_defn)

    defn = lyr.GetLayerDefn()
    lyr.StartTransaction()
    for idx, (area, eas_id, prfedea, geom) in enumerate(records):
      feat = ogr.Feature(defn)
      feat.SetField('AREA', area)
      feat.SetField('EAS_ID', eas_id)
      feat.SetField('PRFEDEA', prfedea)
      feat.SetField('BINCONTENT', b'\x01\x02\x03')
      feat.SetField('INT64', 1234567890123)
      feat.SetField('fld_boolean', idx % 2)
      feat.SetGeometry(geom)
      lyr.CreateFeature(feat)
    lyr.CommitTransaction()
    return records

  def _tx_begin(self, ds: gdal.Dataset, use_api: bool) -> None:
    if use_api:
      ds.StartTransaction()
    else:
      ds.ExecuteSQL('BEGIN')

  def _tx_rollback(self, ds: gdal.Dataset, use_api: bool) -> None:
    if use_api:
      ds.RollbackTransaction()
    else:
      ds.ExecuteSQL('ROLLBACK')

  def _tx_commit(self, ds: gdal.Dataset, use_api: bool) -> None:
    if use_api:
      ds.CommitTransaction()
    else:
      ds.ExecuteSQL('COMMIT')

  def test_read_point_fixture(self) -> None:
    filepath = ogr_util.GetTestFilePath('sqlite/point' + EXT)
    self.assertTrue(pathlib.Path(filepath).exists())
    with self._reopen(filepath) as ds:
      self.assertEqual(ds.GetDriver().ShortName.lower(), DRIVER)
      self.assertEqual(ds.GetLayerCount(), 1)

      layer = ds.GetLayer(0)
      self.assertEqual(layer.GetName(), 'point')
      self.assertEqual(layer.GetFeatureCount(), 1)
      self.assertEqual(layer.GetExtent(), (100.0, 100.0, 0.0, 0.0))

      layer_defn = layer.GetLayerDefn()
      self.assertEqual(layer_defn.GetFieldCount(), 0)
      self.assertEqual(layer_defn.GetGeomType(), ogr.wkbPoint)

      feature = layer.GetNextFeature()
      self.assertIsNotNone(feature)
      self.assertEqual(feature.GetFieldCount(), 0)
      self.assertEqual(feature.GetGeomFieldCount(), 1)
      geom = feature.GetGeometryRef()
      self.assertEqual(geom.ExportToWkt(), 'POINT (100 0)')
      self.assertEqual(geom.GetPoint(), (100.0, 0.0, 0.0))
      self.assertEqual(geom.GetPoint_2D(), (100.0, 0.0))

      srs = geom.GetSpatialReference()
      self.assertIsNotNone(srs)
      expected_srs = osr.SpatialReference()
      expected_srs.ImportFromEPSG(4326)
      self.assertIsSame(
          srs,
          expected_srs,
          options=['IGNORE_DATA_AXIS_TO_SRS_AXIS_MAPPING=YES'],
      )

  def test_create_layer_invalid_format_raises(self) -> None:
    # Upstream: test_ogr_sqlite_2a
    db_path = str(self.vsimem_dir / 'invalid_format.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'FORMAT=FOO not recognised'),
      ):
        ds.CreateLayer('will_fail', options=['FORMAT=FOO'])

  def test_create_layer_duplicate_name_raises(self) -> None:
    # Upstream: test_ogr_sqlite_2b
    db_path = str(self.vsimem_dir / 'dup_layer.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self.assertIsNotNone(ds.CreateLayer('a_layer'))
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Layer a_layer already exists'),
      ):
        ds.CreateLayer('a_layer')

  def test_create_layer_overwrite_custom_fid_and_geom(self) -> None:
    # Upstream: test_ogr_sqlite_2c
    db_path = str(self.vsimem_dir / 'overwrite.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self.assertIsNotNone(ds.CreateLayer('a_layer'))
      lyr = ds.CreateLayer(
          'a_layer',
          options=['FID=my_fid', 'GEOMETRY_NAME=mygeom', 'OVERWRITE=YES'],
      )
      self.assertIsNotNone(lyr)

    with self._reopen(db_path, update=True) as ds:
      lyr = ds.GetLayerByName('a_layer')
      self.assertEqual(lyr.GetGeometryColumn(), 'mygeom')
      self.assertEqual(lyr.GetFIDColumn(), 'my_fid')

  def test_schema_persists_without_features(self) -> None:
    # Upstream: test_ogr_sqlite_2d
    db_path = str(self.vsimem_dir / 'empty_schema.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('tpoly')
      _quick_create_fields(lyr, _TPOLY_FIELDS)
      bool_defn = ogr.FieldDefn('fld_boolean', ogr.OFTInteger)
      bool_defn.SetSubType(ogr.OFSTBoolean)
      lyr.CreateField(bool_defn)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('tpoly')
      self.assertEqual(lyr.GetGeometryColumn(), 'GEOMETRY')
      defn = lyr.GetLayerDefn()
      for field_name, expected_type in _TPOLY_FIELDS:
        with self.subTest(field=field_name):
          idx = defn.GetFieldIndex(field_name)
          self.assertGreaterEqual(idx, 0)
          self.assertEqual(defn.GetFieldDefn(idx).GetType(), expected_type)
      bool_idx = defn.GetFieldIndex('fld_boolean')
      self.assertEqual(defn.GetFieldDefn(bool_idx).GetType(), ogr.OFTInteger)
      self.assertEqual(
          defn.GetFieldDefn(bool_idx).GetSubType(), ogr.OFSTBoolean
      )

  def test_tpoly_attributes_and_filter(self) -> None:
    # Upstream: test_ogr_sqlite_3
    db_path = str(self.vsimem_dir / 'tpoly.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      records = self._populate_tpoly(ds)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('tpoly')
      self.assertEqual(lyr.GetFeatureCount(), 10)
      with _attribute_filter(lyr, 'eas_id < 170'):
        self.assertEqual(lyr.GetFeatureCount(), 5)
        self._assert_field_values(lyr, 'eas_id', [168, 169, 166, 158, 165])

      lyr.ResetReading()
      for idx, (area, eas_id, prfedea, orig_geom) in enumerate(records):
        with self.subTest(feature_index=idx):
          read_feat = lyr.GetNextFeature()
          self.assertIsNotNone(read_feat)
          self._assert_geometry_equal(
              read_feat.GetGeometryRef(), orig_geom, max_error=1e-3
          )
          self.assertAlmostEqual(read_feat.GetField('AREA'), area, delta=1e-6)
          self.assertEqual(read_feat.GetField('EAS_ID'), eas_id)
          self.assertEqual(read_feat.GetField('PRFEDEA'), prfedea)
          self.assertEqual(
              read_feat.GetFieldAsBinary('BINCONTENT'), b'\x01\x02\x03'
          )
          self.assertEqual(read_feat.GetField('INT64'), 1234567890123)
          self.assertEqual(read_feat.GetField('fld_boolean'), idx % 2)
      self.assertIsNone(lyr.GetNextFeature())

  def test_list_all_tables_and_private_layers(self) -> None:
    # Upstream: test_ogr_sqlite_layers
    db_path = str(self.vsimem_dir / 'layers.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      ds.CreateLayer(
          'a_layer',
          options=['FID=my_fid', 'GEOMETRY_NAME=mygeom', 'OVERWRITE=YES'],
      )
      self._populate_tpoly(ds)

    with self._reopen(db_path) as ds:
      self.assertEqual(ds.GetLayerCount(), 2)
      lyr0 = ds.GetLayer(0)
      self.assertEqual(lyr0.GetName(), 'a_layer')
      self.assertEqual(lyr0.GetGeomType(), ogr.wkbUnknown)
      self.assertEqual(lyr0.GetFeatureCount(), 0)

      lyr1 = ds.GetLayer(1)
      self.assertEqual(lyr1.GetName(), 'tpoly')
      self.assertEqual(lyr1.GetGeomType(), ogr.wkbUnknown)
      self.assertEqual(lyr1.GetFeatureCount(), 10)

    with self._reopen(db_path, open_options=['LIST_ALL_TABLES=YES']) as ds:
      self.assertEqual(ds.GetLayerCount(), 5)
      expected_layers = (
          ('a_layer', False),
          ('tpoly', False),
          ('geometry_columns', True),
          ('spatial_ref_sys', True),
          ('sqlite_sequence', True),
      )
      for idx, (name, is_private) in enumerate(expected_layers):
        lyr = ds.GetLayer(idx)
        self.assertIsNotNone(lyr)
        self.assertEqual(lyr.GetName(), name)
        self.assertEqual(ds.IsLayerPrivate(idx), is_private)

  @parameterized.named_parameters(
      dict(testcase_name=name, tag=tag, wkt=wkt)
      for name, tag, wkt in _WKT_TEST_GEOMETRIES
  )
  def test_write_and_read_wkt_geometries(self, tag: str, wkt: str) -> None:
    # Upstream: test_ogr_sqlite_4
    db_path = str(self.vsimem_dir / 'wkt_geoms.sqlite')
    geom = ogr.CreateGeometryFromWkt(wkt)
    self.assertIsNotNone(geom)

    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('geoms')
      lyr.CreateField(ogr.FieldDefn('PRFEDEA', ogr.OFTString))
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometry(geom)
      feat.SetField('PRFEDEA', tag)
      self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('geoms')
      with _attribute_filter(lyr, f"PRFEDEA = '{tag}'"):
        read_feat = lyr.GetNextFeature()
        self.assertIsNotNone(read_feat)
        self._assert_geometry_equal(read_feat.GetGeometryRef(), geom)

  def test_execute_sql_distinct_without_geometry(self) -> None:
    # Upstream: test_ogr_sqlite_5
    db_path = str(self.vsimem_dir / 'sql_distinct.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.GetLayerByName('tpoly')
      for _ in range(2):
        lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))

      with ds.ExecuteSQL(
          'SELECT DISTINCT eas_id FROM tpoly ORDER BY eas_id DESC'
      ) as sql_lyr:
        self.assertEqual(sql_lyr.GetFeatureCount(), 11)
        expected = [179, 173, 172, 171, 170, 169, 168, 166, 165, 158, None]
        self._assert_field_values(sql_lyr, 'eas_id', expected)

  def test_execute_sql_with_geometry(self) -> None:
    # Upstream: test_ogr_sqlite_6
    db_path = str(self.vsimem_dir / 'sql_geom.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      with ds.ExecuteSQL(
          "SELECT * FROM tpoly WHERE prfedea = '35043413'"
      ) as sql_lyr:
        self._assert_field_values(sql_lyr, 'prfedea', ['35043413'])
        sql_lyr.ResetReading()
        feat_read = sql_lyr.GetNextFeature()
        self._assert_geometry_equal(
            feat_read.GetGeometryRef(),
            'POLYGON ((479750.688 4764702.000,479658.594 4764670.000,'
            '479640.094 4764721.000,479735.906 4764752.000,'
            '479750.688 4764702.000))',
            max_error=1e-3,
        )

  def test_spatial_and_attribute_filters(self) -> None:
    # Upstream: test_ogr_sqlite_7
    db_path = str(self.vsimem_dir / 'spatial_filter.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.GetLayerByName('tpoly')
      with _spatial_filter(lyr, 'LINESTRING(479505 4763195,480526 4762819)'):
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self._assert_field_values(lyr, 'eas_id', [158])
        with _attribute_filter(lyr, 'eas_id = 158'):
          self.assertEqual(lyr.GetFeatureCount(), 1)

  def test_layer_transactions_rollback_and_commit(self) -> None:
    # Upstream: test_ogr_sqlite_8
    db_path = str(self.vsimem_dir / 'layer_tx.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.GetLayerByName('tpoly')

      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT(10 20)'))
      feat.SetField('PRFEDEA', 'rollbacktest')

      lyr.StartTransaction()
      lyr.CreateFeature(feat)
      lyr.RollbackTransaction()

      with _attribute_filter(lyr, "PRFEDEA = 'rollbacktest'"):
        self.assertIsNone(lyr.GetNextFeature())

      lyr.StartTransaction()
      lyr.CreateFeature(feat)
      lyr.CommitTransaction()

      with _attribute_filter(lyr, "PRFEDEA = 'rollbacktest'"):
        committed = lyr.GetNextFeature()
        self.assertIsNotNone(committed)
        self._assert_geometry_equal(committed.GetGeometryRef(), 'POINT (10 20)')

  def test_set_feature_and_non_existing_errors(self) -> None:
    # Upstream: test_ogr_sqlite_9
    db_path = str(self.vsimem_dir / 'set_feature.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.GetLayerByName('tpoly')

      with _attribute_filter(lyr, 'eas_id = 158'):
        feat = lyr.GetNextFeature()
      self.assertIsNotNone(feat)

      feat.SetField('PRFEDEA', 'SetWorked')
      self.assertEqual(lyr.SetFeature(feat), ogr.OGRERR_NONE)

      with _attribute_filter(lyr, 'eas_id = 158'):
        updated = lyr.GetNextFeature()
      self.assertIsNotNone(updated)
      self.assertEqual(updated.GetField('PRFEDEA'), 'SetWorked')

      feat.SetFID(-10)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Non existing feature'),
      ):
        lyr.SetFeature(feat)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Non existing feature'),
      ):
        lyr.DeleteFeature(-10)
      with ogr.ExceptionMgr(useExceptions=False), gdal.quiet_errors():
        gdal.ErrorReset()
        self.assertEqual(lyr.SetFeature(feat), ogr.OGRERR_NON_EXISTING_FEATURE)
        self.assertEqual(
            lyr.DeleteFeature(-10), ogr.OGRERR_NON_EXISTING_FEATURE
        )
        self.assertEqual(gdal.GetLastErrorMsg(), '')

  def test_get_feature_by_fid(self) -> None:
    # Upstream: test_ogr_sqlite_10
    db_path = str(self.vsimem_dir / 'get_feature.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.GetLayerByName('tpoly')
      with _attribute_filter(lyr, 'eas_id = 158'):
        feat = lyr.GetNextFeature()
      self.assertIsNotNone(feat)

      by_fid = lyr.GetFeature(feat.GetFID())
      self.assertIsNotNone(by_fid)
      self.assertEqual(by_fid.GetField('PRFEDEA'), feat.GetField('PRFEDEA'))
      self._assert_geometry_equal(
          by_fid.GetGeometryRef(), feat.GetGeometryRef()
      )

  def test_format_wkb_preserves_geometry_after_create_field(self) -> None:
    # Upstream: test_ogr_sqlite_11
    db_path = str(self.vsimem_dir / 'format_wkb.sqlite')
    geom = ogr.CreateGeometryFromWkt('POINT(0 1)')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('geomwkb', options=['FORMAT=WKB'])
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometry(geom)
      lyr.CreateFeature(feat)
      # Release the Feature before CreateField() resizes the shared LayerDefn.
      del feat
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('geomwkb')
      feat = lyr.GetNextFeature()
      self.assertIsNotNone(feat)
      self._assert_geometry_equal(feat.GetGeometryRef(), geom, max_error=1e-3)

  def test_format_wkt_and_sql_query(self) -> None:
    # Upstream: test_ogr_sqlite_12
    db_path = str(self.vsimem_dir / 'format_wkt.sqlite')
    geom = ogr.CreateGeometryFromWkt('POINT(0 1)')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('geomwkt', options=['FORMAT=WKT'])
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometry(geom)
      lyr.CreateFeature(feat)
      # Release the Feature before CreateField() resizes the shared LayerDefn.
      del feat
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('geomwkt')
      feat = lyr.GetNextFeature()
      self.assertIsNotNone(feat)
      self._assert_geometry_equal(feat.GetGeometryRef(), geom, max_error=1e-3)
      with ds.ExecuteSQL('SELECT * FROM geomwkt') as sql_lyr:
        next_feat = sql_lyr.GetNextFeature()
        self.assertIsNotNone(next_feat)
        self._assert_geometry_equal(
            next_feat.GetGeometryRef(), geom, max_error=1e-3
        )
        feat0 = sql_lyr.GetFeature(0)
        self.assertIsNotNone(feat0)
        self._assert_geometry_equal(
            feat0.GetGeometryRef(), geom, max_error=1e-3
        )

  def test_srid_deduplication_in_spatial_ref_sys(self) -> None:
    # Upstream: test_ogr_sqlite_13
    db_path = str(self.vsimem_dir / 'srid_dedup.sqlite')
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)
    approx_srs = osr.SpatialReference()
    approx_srs.SetFromUserInput(
        'GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,'
        '298.257223563]],PRIMEM["Greenwich",0],'
        'UNIT["degree",0.0174532925199433],AUTHORITY["EPSG","4326"]]'
    )

    with self.driver.CreateVector(db_path) as ds:
      ds.CreateLayer('wgs84layer', srs=srs)

    with self._reopen(db_path, update=True) as ds:
      lyr = ds.GetLayerByName('wgs84layer')
      self.assertIsSame(
          lyr.GetSpatialRef(),
          srs,
          options=['IGNORE_DATA_AXIS_TO_SRS_AXIS_MAPPING=YES'],
      )
      ds.CreateLayer('wgs84layer_approx', srs=approx_srs)
      self.assertEqual(
          self._query_scalar(ds, 'SELECT COUNT(*) FROM spatial_ref_sys'), 1
      )

  def test_basic_column_types_and_duplication(self) -> None:
    # Upstream: test_ogr_sqlite_14
    db_path = str(self.vsimem_dir / 'column_types.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('testtypes')
      _quick_create_fields(
          lyr,
          (
              ('INTEGER', ogr.OFTInteger),
              ('FLOAT', ogr.OFTReal),
              ('STRING', ogr.OFTString),
              ('BLOB', ogr.OFTBinary),
              ('BLOB2', ogr.OFTBinary),
          ),
      )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('INTEGER', 1)
      feat.SetField('FLOAT', 1.2)
      feat.SetField('STRING', "myString'a")
      feat.SetField('BLOB', b'\x00\x01\xff')
      lyr.CreateFeature(feat)

    with self._reopen(db_path, update=True) as ds:
      lyr = ds.GetLayerByName('testtypes')
      first = lyr.GetNextFeature()
      dup = ogr.Feature(lyr.GetLayerDefn())
      dup.SetFrom(first)
      lyr.CreateFeature(dup)

      lyr.ResetReading()
      rows = list(lyr)
      self.assertLen(rows, 2)
      for feat in rows:
        self.assertEqual(feat.GetField('INTEGER'), 1)
        self.assertAlmostEqual(feat.GetField('FLOAT'), 1.2)
        self.assertEqual(feat.GetField('STRING'), "myString'a")
        self.assertEqual(feat.GetFieldAsString('BLOB'), '0001FF')
        self.assertEqual(feat.GetFieldAsBinary('BLOB'), b'\x00\x01\xff')
        self.assertTrue(feat.IsFieldNull('BLOB2'))

  def test_format_spatialite_geometries_on_sqlite_db(self) -> None:
    # Upstream: test_ogr_sqlite_15
    db_path = str(self.vsimem_dir / 'format_spatialite.sqlite')
    with gdal.quiet_warnings():
      geoms = [
          ogr.CreateGeometryFromWkt(wkt) for wkt in _SPATIALITE_BLOB_GEOMETRIES
      ]
    with self.driver.CreateVector(db_path) as ds:
      with gdal.quiet_warnings():
        lyr = ds.CreateLayer('geomspatialite', options=['FORMAT=SPATIALITE'])
      lyr.StartTransaction()
      for geom in geoms:
        feat = ogr.Feature(lyr.GetLayerDefn())
        feat.SetGeometry(geom)
        lyr.CreateFeature(feat)
      lyr.CommitTransaction()

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('geomspatialite')
      for expected in geoms:
        with gdal.quiet_warnings():
          feat_read = lyr.GetNextFeature()
        self.assertIsNotNone(feat_read)
        self._assert_geometry_equal(
            feat_read.GetGeometryRef(), expected, max_error=1e-3
        )
      with ds.ExecuteSQL('SELECT * FROM geomspatialite') as sql_lyr:
        next_feat = sql_lyr.GetNextFeature()
        self.assertIsNotNone(next_feat)
        self._assert_geometry_equal(
            next_feat.GetGeometryRef(), geoms[0], max_error=1e-3
        )
        feat0 = sql_lyr.GetFeature(0)
        self.assertIsNotNone(feat0)
        self._assert_geometry_equal(
            feat0.GetGeometryRef(), geoms[0], max_error=1e-3
        )

  def test_format_spatialite_typed_2d_and_downgraded_layers(self) -> None:
    # Upstream: test_ogr_spatialite_5 (non-measured Z and POINT M/ZM via
    # FORMAT=SPATIALITE; COMPRESS_GEOM=YES requires HAVE_SPATIALITE >= 2.4.0).
    db_path = str(self.vsimem_dir / 'spatialite_blobs_2d.sqlite')
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)

    with self.driver.CreateVector(db_path) as ds:
      for idx, wkt in enumerate(_SPATIALITE_NONLINE_M_GEOMETRIES):
        geom = ogr.CreateGeometryFromWkt(wkt)
        with gdal.quiet_warnings():
          lyr = ds.CreateLayer(
              f'test{idx}',
              geom_type=geom.GetGeometryType(),
              srs=srs,
              options=['FORMAT=SPATIALITE'],
          )
        feat = ogr.Feature(lyr.GetLayerDefn())
        feat.SetGeometry(geom)
        self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)
        del feat

    # Plain SQLite geometry_columns stores coord_dimension > 2 for Z/M/ZM,
    # so reopen reports 25D layer type while m_bSpatialite2D writes 2D blobs.
    with self._reopen(db_path) as ds:
      for idx, wkt in enumerate(_SPATIALITE_NONLINE_M_GEOMETRIES):
        with self.subTest(wkt=wkt):
          geom = ogr.CreateGeometryFromWkt(wkt)
          base_type = ogr.GT_Flatten(geom.GetGeometryType())
          expected_lyr_type = (
              ogr.GT_SetZ(base_type)
              if geom.Is3D() or geom.IsMeasured()
              else base_type
          )
          geom.SetCoordinateDimension(2)
          lyr = ds.GetLayer(idx)
          self.assertEqual(lyr.GetGeomType(), expected_lyr_type)
          feat = lyr.GetNextFeature()
          self.assertIsNotNone(feat)
          got = feat.GetGeometryRef()
          self.assertEqual(got.CoordinateDimension(), 2)
          self.assertEqual(got.ExportToIsoWkt(), geom.ExportToIsoWkt())

  def test_create_layer_on_readonly_raises(self) -> None:
    # Upstream: test_ogr_sqlite_15bis
    db_path = str(self.vsimem_dir / 'readonly.sqlite')
    with self.driver.CreateVector(db_path):
      pass
    with self._reopen(db_path, update=False) as ds:
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'opened read-only'),
      ):
        ds.CreateLayer('will_fail')

  def test_read_fgf_geometries(self) -> None:
    # Upstream: test_ogr_sqlite_16
    db_path = str(self.vsimem_dir / 'fgf.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      ds.ExecuteSQL(
          'INSERT INTO geometry_columns (f_table_name, f_geometry_column, '
          'geometry_type, coord_dimension, geometry_format) '
          "VALUES ('fgf_table', 'GEOMETRY', 0, 2, 'FGF')"
      )
      ds.ExecuteSQL(
          'CREATE TABLE fgf_table (OGC_FID INTEGER PRIMARY KEY, GEOMETRY BLOB)'
      )
      for fid, blob_sql, _ in _FGF_TEST_ROWS:
        ds.ExecuteSQL(
            'INSERT INTO fgf_table (OGC_FID, GEOMETRY) '
            f'VALUES ({fid}, {blob_sql})'
        )

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('fgf_table')
      for fid, _, expected_wkt in _FGF_TEST_ROWS:
        with self.subTest(fid=fid):
          # Two-vertex POLYGON FGF fixtures emit an unclosed-ring warning.
          with gdal.quiet_warnings():
            feat = lyr.GetNextFeature()
          self.assertIsNotNone(feat)
          geom = feat.GetGeometryRef()
          if expected_wkt is None:
            self.assertIsNone(geom)
          else:
            self.assertEqual(geom.ExportToWkt(), expected_wkt)

  def test_non_epsg_srs_round_trip(self) -> None:
    # Upstream: test_ogr_sqlite_18 (on plain SQLite metadata DB)
    db_path = str(self.vsimem_dir / 'non_epsg_srs.sqlite')
    srs = osr.SpatialReference()
    srs.SetFromUserInput('+proj=vandg')
    with self.driver.CreateVector(db_path) as ds:
      ds.CreateLayer('nonepsgsrs', srs=srs)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('nonepsgsrs')
      got_srs = lyr.GetSpatialRef()
      self.assertIsNotNone(got_srs)
      self.assertIn('VanDerGrinten', got_srs.ExportToWkt())
      with ds.ExecuteSQL(
          'SELECT * FROM spatial_ref_sys ORDER BY srid DESC LIMIT 1'
      ) as sql_lyr:
        feat = sql_lyr.GetNextFeature()
        self.assertIsNotNone(feat)
        # Plain SQLite metadata DB leaves auth_name NULL for non-authority SRS
        # (upstream SPATIALITE=YES inserts 'OGR' due to NOT NULL constraint).
        self.assertIsNone(feat.GetField('auth_name'))
        self.assertIn('VanDerGrinten', feat.GetField('srtext'))

  def test_init_with_epsg_populates_spatial_ref_sys(self) -> None:
    # Upstream: test_ogr_sqlite_20
    db_path = str(self.vsimem_dir / 'init_epsg.sqlite')
    with self.driver.CreateVector(
        db_path, options=['INIT_WITH_EPSG=YES']
    ) as ds:
      srs = osr.SpatialReference()
      srs.SetFromUserInput('EPSG:26632')
      ds.CreateLayer('test', srs=srs)

    with self._reopen(db_path) as ds:
      count = self._query_scalar(ds, 'SELECT COUNT(*) FROM spatial_ref_sys')
      self.assertGreaterEqual(count, 3945)
      lyr = ds.GetLayerByName('test')
      expected_srs = osr.SpatialReference()
      expected_srs.ImportFromEPSG(26632)
      got_srs = lyr.GetSpatialRef()
      self.assertIsNotNone(got_srs)
      self.assertEqual(got_srs.GetAuthorityCode(None), '26632')
      self.assertEqual(
          got_srs.ExportToPrettyWkt(), expected_srs.ExportToPrettyWkt()
      )
      srs_from_wkt = osr.SpatialReference()
      srs_from_wkt.ImportFromWkt(expected_srs.ExportToWkt())
      self.assertIsSame(
          got_srs,
          srs_from_wkt,
          options=['IGNORE_DATA_AXIS_TO_SRS_AXIS_MAPPING=YES'],
      )

  def test_copy_layer_from_table_and_sql_result(self) -> None:
    # Upstream: test_ogr_sqlite_21, test_ogr_sqlite_22
    db_path = str(self.vsimem_dir / 'copy_layer.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      src_lyr = ds.GetLayerByName('tpoly')
      copy_lyr = ds.CopyLayer(src_lyr, 'tpoly_2')
      self.assertEqual(copy_lyr.GetFeatureCount(), src_lyr.GetFeatureCount())

      with ds.ExecuteSQL('SELECT * FROM tpoly') as sql_lyr:
        sql_copy = ds.CopyLayer(sql_lyr, 'tpoly_3')
        self.assertEqual(sql_copy.GetFeatureCount(), sql_lyr.GetFeatureCount())

    with self._reopen(db_path) as ds:
      for name in ('tpoly_2', 'tpoly_3'):
        lyr = ds.GetLayerByName(name)
        self.assertEqual(lyr.GetFeatureCount(), 10)
        feat = lyr.GetNextFeature()
        self.assertEqual(feat.GetField('EAS_ID'), 168)

  def test_ignored_fields_and_ignored_geometry(self) -> None:
    # Upstream: test_ogr_sqlite_23
    db_path = str(self.vsimem_dir / 'ignored_fields.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.GetLayerByName('tpoly')
      lyr.SetIgnoredFields(['AREA'])
      lyr.ResetReading()

      feat1 = lyr.GetNextFeature()
      self.assertFalse(feat1.IsFieldSet('AREA'))
      self.assertEqual(feat1.GetFieldAsInteger('EAS_ID'), 168)
      self._assert_geometry_equal(
          feat1.GetGeometryRef(),
          'POLYGON ((479819.84375 4765180.5,479690.1875 4765259.5,'
          '479647.0 4765369.5,479730.375 4765400.5,480039.03125 4765539.5,'
          '480035.34375 4765558.5,480159.78125 4765610.5,'
          '480202.28125 4765482.0,480365.0 4765015.5,480389.6875 4764950.0,'
          '480133.96875 4764856.5,480080.28125 4764979.5,'
          '480082.96875 4765049.5,480088.8125 4765139.5,'
          '480059.90625 4765239.5,480019.71875 4765319.5,'
          '479980.21875 4765409.5,479909.875 4765370.0,'
          '479859.875 4765270.0,479819.84375 4765180.5))',
          max_error=1e-8,
      )

      fd = lyr.GetLayerDefn()
      self.assertTrue(fd.GetFieldDefn(0).IsIgnored())
      self.assertFalse(fd.GetFieldDefn(1).IsIgnored())
      self.assertFalse(fd.IsGeometryIgnored())
      self.assertFalse(fd.IsStyleIgnored())

      fd.SetGeometryIgnored(1)
      self.assertTrue(fd.IsGeometryIgnored())

      feat2 = lyr.GetNextFeature()
      self.assertIsNone(feat2.GetGeometryRef())
      self.assertFalse(feat2.IsFieldSet('AREA'))
      self.assertEqual(feat2.GetFieldAsInteger('EAS_ID'), 179)

  def test_execute_sql_ogrsql_vs_sqlite_dialect(self) -> None:
    # Upstream: test_ogr_sqlite_24
    db_path = str(self.vsimem_dir / 'ogrsql_dialect.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test')
      for wkt in ('POINT(0 1)', 'LINESTRING(2 3)', 'POLYGON((4 5,6 7))'):
        feat = ogr.Feature(lyr.GetLayerDefn())
        feat.SetGeometry(ogr.CreateGeometryFromWkt(wkt))
        lyr.CreateFeature(feat)

    with self._reopen(db_path) as ds:
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'no such column: OGR_GEOMETRY'),
      ):
        ds.ExecuteSQL('SELECT OGR_GEOMETRY FROM test')

      with ds.ExecuteSQL('SELECT * FROM test') as sql_lyr:
        with _attribute_filter(sql_lyr, "OGR_GEOMETRY = 'POLYGON'"):
          feat = sql_lyr.GetNextFeature()
          self.assertIsNotNone(feat)
          self.assertEqual(feat.GetGeometryRef().GetGeometryName(), 'POLYGON')

      lyr = ds.GetLayerByName('test')
      with _attribute_filter(lyr, "OGR_GEOMETRY = 'POLYGON'"):
        with (
            gdal.quiet_errors(),
            self.assertRaisesRegex(
                RuntimeError, r'no such column: OGR_GEOMETRY'
            ),
        ):
          lyr.GetNextFeature()

      with ds.ExecuteSQL(
          'SELECT OGR_GEOMETRY FROM test', dialect='OGRSQL'
      ) as sql_lyr:
        with _attribute_filter(sql_lyr, "OGR_GEOMETRY = 'POLYGON'"):
          feat = sql_lyr.GetNextFeature()
          self.assertIsNotNone(feat)
          self.assertEqual(feat.GetField(0), 'POLYGON')

      with ds.ExecuteSQL(
          "SELECT OGR_GEOMETRY FROM test WHERE OGR_GEOMETRY = 'POLYGON'",
          dialect='OGRSQL',
      ) as sql_lyr:
        feat = sql_lyr.GetNextFeature()
        self.assertIsNotNone(feat)
        self.assertEqual(feat.GetField(0), 'POLYGON')

  def test_in_memory_database_has_geometry_columns(self) -> None:
    # Upstream: test_ogr_sqlite_26
    with self.driver.CreateVector(':memory:') as ds:
      self.assertEqual(
          self._query_scalar(ds, 'SELECT COUNT(*) FROM geometry_columns'), 0
      )
      lyr = ds.CreateLayer('pts', geom_type=ogr.wkbPoint)
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT (5 6)'))
      lyr.CreateFeature(feat)
      self.assertEqual(
          self._query_scalar(ds, 'SELECT COUNT(*) FROM geometry_columns'), 1
      )

  def test_create_empty_feature_and_empty_sql_result(self) -> None:
    # Upstream: test_ogr_sqlite_29, test_ogr_sqlite_30
    db_path = str(self.vsimem_dir / 'empty_feat_sql.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      lyr = ds.CreateLayer('empty_test')
      self.assertEqual(
          lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn())), ogr.OGRERR_NONE
      )
      self.assertEqual(lyr.GetFeatureCount(), 1)
      with ds.ExecuteSQL('SELECT * FROM tpoly WHERE eas_id = 12345') as sql_lyr:
        self.assertIsNone(sql_lyr.GetNextFeature())

  def test_multiple_geometry_columns(self) -> None:
    # Upstream: test_ogr_sqlite_31 & test_ogr_spatialite_8 (table paths)
    db_path = str(self.vsimem_dir / 'multi_geom.sqlite')
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)

    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test', geom_type=ogr.wkbNone)
      for name, gtype in (
          ('geom1', ogr.wkbPoint),
          ('geom2', ogr.wkbLineString),
      ):
        gfld = ogr.GeomFieldDefn(name, gtype)
        gfld.SetSpatialRef(srs)
        lyr.CreateGeomField(gfld)
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))

      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('foo', 'bar')
      feat.SetGeomFieldDirectly(0, ogr.CreateGeometryFromWkt('POINT(0 -1)'))
      feat.SetGeomFieldDirectly(
          1, ogr.CreateGeometryFromWkt('LINESTRING(0 -1,2 3)')
      )
      lyr.CreateFeature(feat)
      lyr.ResetReading()
      feat_read = lyr.GetNextFeature()
      self.assertIsNotNone(feat_read)
      self.assertEqual(
          feat_read.GetGeomFieldRef('geom1').ExportToWkt(), 'POINT (0 -1)'
      )
      self.assertEqual(
          feat_read.GetGeomFieldRef('geom2').ExportToWkt(),
          'LINESTRING (0 -1,2 3)',
      )
      feat_read.SetGeomFieldDirectly(0, ogr.CreateGeometryFromWkt('POINT(0 1)'))
      feat_read.SetGeomFieldDirectly(
          1, ogr.CreateGeometryFromWkt('LINESTRING(0 1,2 3)')
      )
      self.assertEqual(lyr.SetFeature(feat_read), ogr.OGRERR_NONE)

    with self._reopen(db_path) as ds:
      lyr1 = ds.GetLayerByName('test(geom1)')
      self.assertEqual(lyr1.GetLayerDefn().GetFieldCount(), 1)
      self.assertEqual(lyr1.GetGeometryColumn(), 'geom1')
      self.assertEqual(lyr1.GetGeomType(), ogr.wkbPoint)
      lyr1.SetSpatialFilterRect(-1, -1, 10, 10)
      feat1 = lyr1.GetNextFeature()
      self.assertEqual(feat1.GetFID(), 1)
      self.assertEqual(feat1.GetGeometryRef().ExportToWkt(), 'POINT (0 1)')

      lyr2 = ds.GetLayerByName('test(geom2)')
      self.assertEqual(lyr2.GetLayerDefn().GetFieldCount(), 1)
      self.assertEqual(lyr2.GetGeometryColumn(), 'geom2')
      self.assertEqual(lyr2.GetGeomType(), ogr.wkbLineString)
      lyr2.SetSpatialFilterRect(-1, -1, 10, 10)
      feat2 = lyr2.GetNextFeature()
      self.assertEqual(feat2.GetFID(), 1)
      self.assertEqual(
          feat2.GetGeometryRef().ExportToWkt(), 'LINESTRING (0 1,2 3)'
      )

      lyr_all = ds.GetLayerByName('test')
      self.assertEqual(lyr_all.GetLayerDefn().GetGeomFieldCount(), 2)
      lyr_all.SetSpatialFilterRect(1, -1, -1, 10, 10)
      feat_all = lyr_all.GetNextFeature()
      self.assertEqual(feat_all.GetFID(), 1)
      self.assertEqual(
          feat_all.GetGeomFieldRef('geom1').ExportToWkt(), 'POINT (0 1)'
      )
      self.assertEqual(
          feat_all.GetGeomFieldRef('geom2').ExportToWkt(),
          'LINESTRING (0 1,2 3)',
      )

      with ds.ExecuteSQL('SELECT foo, geom2 FROM test') as sql_lyr:
        sql_lyr.SetSpatialFilterRect(-1, -1, 10, 10)
        sql_feat = sql_lyr.GetNextFeature()
        self.assertIsNotNone(sql_feat)
        self.assertEqual(
            sql_feat.GetGeometryRef().ExportToWkt(), 'LINESTRING (0 1,2 3)'
        )
      with gdal.quiet_errors():
        self.assertIsNone(ds.GetLayerByName('invalid_layer_name(geom1)'))

  def test_datetime_date_and_time_fields(self) -> None:
    # Upstream: test_ogr_sqlite_32
    db_path = str(self.vsimem_dir / 'datetime.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test')
      _quick_create_fields(
          lyr,
          (
              ('datetimefield', ogr.OFTDateTime),
              ('datefield', ogr.OFTDate),
              ('timefield', ogr.OFTTime),
          ),
      )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('datetimefield', '2012/08/23 21:24:00  ')
      feat.SetField('datefield', '2012/08/23  ')
      feat.SetField('timefield', '21:24:00  ')
      lyr.CreateFeature(feat)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayer(0)
      defn = lyr.GetLayerDefn()
      self.assertEqual(defn.GetFieldDefn(0).GetType(), ogr.OFTDateTime)
      self.assertEqual(defn.GetFieldDefn(1).GetType(), ogr.OFTDate)
      self.assertEqual(defn.GetFieldDefn(2).GetType(), ogr.OFTTime)
      feat = lyr.GetNextFeature()
      self.assertEqual(feat.GetField('datetimefield'), '2012/08/23 21:24:00')
      self.assertEqual(feat.GetField('datefield'), '2012/08/23')
      self.assertEqual(feat.GetField('timefield'), '21:24:00')

  def test_srid_layer_creation_option(self) -> None:
    # Upstream: test_ogr_sqlite_33
    db_path = str(self.vsimem_dir / 'srid_option.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      srs = osr.SpatialReference()
      srs.ImportFromEPSG(4326)
      ds.CreateLayer('test1', srs=srs)
      ds.CreateLayer('test2', options=['SRID=4326'])
      with gdal.quiet_warnings():
        gdal.ErrorReset()
        ds.CreateLayer('test3', options=['SRID=123456'])
        self.assertIn('SRID 123456', gdal.GetLastErrorMsg())

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('test2')
      self.assertIsSame(
          lyr.GetSpatialRef(),
          srs,
          options=['IGNORE_DATA_AXIS_TO_SRS_AXIS_MAPPING=YES'],
      )
      with ds.ExecuteSQL(
          'SELECT * FROM geometry_columns WHERE srid = 123456'
      ) as sql_lyr:
        self.assertIsNotNone(sql_lyr.GetNextFeature())
      with ds.ExecuteSQL(
          'SELECT * FROM spatial_ref_sys WHERE srid = 123456'
      ) as sql_lyr:
        self.assertIsNone(sql_lyr.GetNextFeature())

  @parameterized.named_parameters(
      dict(testcase_name='plain', sql='SELECT * FROM test'),
      dict(testcase_name='group_by', sql='SELECT * FROM test GROUP BY foo'),
      dict(testcase_name='order_by', sql='SELECT * FROM test ORDER BY foo'),
      dict(testcase_name='limit', sql='SELECT * FROM test LIMIT 1'),
      dict(testcase_name='where', sql='SELECT * FROM test WHERE 1=1'),
      dict(
          testcase_name='where_group_by',
          sql='SELECT * FROM test WHERE 1=1 GROUP BY foo',
      ),
      dict(
          testcase_name='where_order_by',
          sql='SELECT * FROM test WHERE 1=1 ORDER BY foo',
      ),
      dict(
          testcase_name='where_limit',
          sql='SELECT * FROM test WHERE 1=1 LIMIT 1',
      ),
  )
  def test_sql_result_layer_attribute_and_spatial_filters(
      self, sql: str
  ) -> None:
    # Upstream: test_ogr_sqlite_35
    db_path = str(self.vsimem_dir / 'sql_filters.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test')
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('foo', 'bar')
      feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT (1 1)'))
      lyr.CreateFeature(feat)

      with ds.ExecuteSQL(sql) as sql_lyr:
        with _attribute_filter(sql_lyr, "foo = 'bar'"):
          sql_lyr.ResetReading()
          self.assertIsNotNone(sql_lyr.GetNextFeature())

        with _attribute_filter(sql_lyr, "foo = 'baz'"):
          sql_lyr.ResetReading()
          self.assertIsNone(sql_lyr.GetNextFeature())

        sql_lyr.ResetReading()
        self.assertIsNotNone(sql_lyr.GetNextFeature())

        with (
            _spatial_filter(sql_lyr, 0, 0, 2, 2),
            _attribute_filter(sql_lyr, "foo = 'bar'"),
        ):
          sql_lyr.ResetReading()
          self.assertIsNotNone(sql_lyr.GetNextFeature())

        with (
            _attribute_filter(sql_lyr, "foo = 'bar'"),
            _spatial_filter(sql_lyr, 1.5, 1.5, 2, 2),
        ):
          sql_lyr.ResetReading()
          self.assertIsNone(sql_lyr.GetNextFeature())

        with _spatial_filter(sql_lyr, 0, 0, 2, 2):
          sql_lyr.ResetReading()
          self.assertIsNotNone(sql_lyr.GetNextFeature())

  def test_fid64_support(self) -> None:
    # Upstream: test_ogr_sqlite_36
    db_path = str(self.vsimem_dir / 'fid64.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test')
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('foo', 'bar')
      feat.SetFID(1234567890123)
      lyr.CreateFeature(feat)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayer(0)
      self.assertIsNone(lyr.GetMetadataItem(''))

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetMetadataItem(ogr.OLMD_FID64), 'YES')
      self.assertIn(ogr.OLMD_FID64, lyr.GetMetadata())
      feat = lyr.GetNextFeature()
      self.assertEqual(feat.GetFID(), 1234567890123)
      self.assertEqual(feat.GetField('foo'), 'bar')

  def test_not_nullable_fields_and_geom_fields(self) -> None:
    # Upstream: test_ogr_sqlite_37
    db_path = str(self.vsimem_dir / 'notnull.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test', geom_type=ogr.wkbNone)
      fld = ogr.FieldDefn('field_not_nullable', ogr.OFTString)
      fld.SetNullable(0)
      lyr.CreateField(fld)
      lyr.CreateField(ogr.FieldDefn('field_nullable', ogr.OFTString))

      gfld = ogr.GeomFieldDefn('geomfield_not_nullable', ogr.wkbPoint)
      gfld.SetNullable(0)
      lyr.CreateGeomField(gfld)
      lyr.CreateGeomField(ogr.GeomFieldDefn('geomfield_nullable', ogr.wkbPoint))

      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('field_not_nullable', 'not_null')
      feat.SetGeomFieldDirectly(
          'geomfield_not_nullable', ogr.CreateGeometryFromWkt('POINT(0 0)')
      )
      lyr.CreateFeature(feat)

      missing_geom = ogr.Feature(lyr.GetLayerDefn())
      missing_geom.SetField('field_not_nullable', 'not_null')
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'NOT NULL'),
      ):
        lyr.CreateFeature(missing_geom)

      missing_field = ogr.Feature(lyr.GetLayerDefn())
      missing_field.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(0 0)'))
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'NOT NULL'),
      ):
        lyr.CreateFeature(missing_field)

    with self._reopen(db_path, update=True) as ds:
      lyr = ds.GetLayerByName('test')
      defn = lyr.GetLayerDefn()
      self.assertEqual(
          defn.GetFieldDefn(
              defn.GetFieldIndex('field_not_nullable')
          ).IsNullable(),
          0,
      )
      self.assertEqual(
          defn.GetFieldDefn(defn.GetFieldIndex('field_nullable')).IsNullable(),
          1,
      )
      self.assertEqual(
          defn.GetGeomFieldDefn(
              defn.GetGeomFieldIndex('geomfield_not_nullable')
          ).IsNullable(),
          0,
      )
      self.assertEqual(
          defn.GetGeomFieldDefn(
              defn.GetGeomFieldIndex('geomfield_nullable')
          ).IsNullable(),
          1,
      )

      src_fd = defn.GetFieldDefn(defn.GetFieldIndex('field_not_nullable'))
      fd_nullable = ogr.FieldDefn('now_nullable', src_fd.GetType())
      fd_nullable.SetNullable(1)
      lyr.AlterFieldDefn(
          defn.GetFieldIndex('field_not_nullable'),
          fd_nullable,
          ogr.ALTER_ALL_FLAG,
      )
      self.assertEqual(
          lyr.GetLayerDefn()
          .GetFieldDefn(lyr.GetLayerDefn().GetFieldIndex('now_nullable'))
          .IsNullable(),
          1,
      )

      ds.ExecuteSQL(
          "UPDATE test SET field_nullable = '' WHERE field_nullable IS NULL"
      )
      src_fd = lyr.GetLayerDefn().GetFieldDefn(
          lyr.GetLayerDefn().GetFieldIndex('field_nullable')
      )
      fd_notnull = ogr.FieldDefn('now_not_nullable', src_fd.GetType())
      fd_notnull.SetNullable(0)
      lyr.AlterFieldDefn(
          lyr.GetLayerDefn().GetFieldIndex('field_nullable'),
          fd_notnull,
          ogr.ALTER_ALL_FLAG,
      )
      self.assertEqual(
          lyr.GetLayerDefn()
          .GetFieldDefn(lyr.GetLayerDefn().GetFieldIndex('now_not_nullable'))
          .IsNullable(),
          0,
      )

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('test')
      defn = lyr.GetLayerDefn()
      self.assertEqual(
          defn.GetFieldDefn(
              defn.GetFieldIndex('now_not_nullable')
          ).IsNullable(),
          0,
      )
      self.assertEqual(
          defn.GetFieldDefn(defn.GetFieldIndex('now_nullable')).IsNullable(), 1
      )
      self.assertEqual(
          defn.GetGeomFieldDefn(
              defn.GetGeomFieldIndex('geomfield_not_nullable')
          ).IsNullable(),
          0,
      )
      self.assertEqual(
          defn.GetGeomFieldDefn(
              defn.GetGeomFieldIndex('geomfield_nullable')
          ).IsNullable(),
          1,
      )

  def test_default_values(self) -> None:
    # Upstream: test_ogr_sqlite_38
    db_path = str(self.vsimem_dir / 'defaults.sqlite')
    field_specs = (
        ('field_string', ogr.OFTString, "'a''b'"),
        ('field_int', ogr.OFTInteger, '123'),
        ('field_real', ogr.OFTReal, '1.23'),
        ('field_nodefault', ogr.OFTInteger, None),
        ('field_datetime', ogr.OFTDateTime, 'CURRENT_TIMESTAMP'),
        ('field_datetime2', ogr.OFTDateTime, "'2015/06/30 12:34:56'"),
        (
            'field_datetime3',
            ogr.OFTDateTime,
            "(strftime('%Y-%m-%dT%H:%M:%fZ','now'))",
        ),
        ('field_datetime4', ogr.OFTDateTime, "'2015/06/30 12:34:56.123'"),
        ('field_date', ogr.OFTDate, 'CURRENT_DATE'),
        ('field_time', ogr.OFTTime, 'CURRENT_TIME'),
    )
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test', geom_type=ogr.wkbNone)
      for name, ftype, default in field_specs:
        fd = ogr.FieldDefn(name, ftype)
        if default is not None:
          fd.SetDefault(default)
        lyr.CreateField(fd)
      lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))

    with self._reopen(db_path, update=True) as ds:
      lyr = ds.GetLayerByName('test')
      defn = lyr.GetLayerDefn()
      for name, _, expected_default in field_specs:
        self.assertEqual(
            defn.GetFieldDefn(defn.GetFieldIndex(name)).GetDefault(),
            expected_default,
        )

      feat = lyr.GetNextFeature()
      self.assertEqual(feat.GetField('field_string'), "a'b")
      self.assertEqual(feat.GetField('field_int'), 123)
      self.assertAlmostEqual(feat.GetField('field_real'), 1.23)
      self.assertTrue(feat.IsFieldNull('field_nodefault'))
      self.assertTrue(feat.IsFieldSetAndNotNull('field_datetime'))
      self.assertEqual(feat.GetField('field_datetime2'), '2015/06/30 12:34:56')
      self.assertEqual(
          feat.GetField('field_datetime4'), '2015/06/30 12:34:56.123'
      )
      self.assertTrue(feat.IsFieldSetAndNotNull('field_datetime3'))
      self.assertTrue(feat.IsFieldSetAndNotNull('field_date'))
      self.assertTrue(feat.IsFieldSetAndNotNull('field_time'))
      # Release the Feature before AlterFieldDefn mutates the LayerDefn.
      del feat

      # Change DEFAULT value and drop DEFAULT value.
      str_idx = defn.GetFieldIndex('field_string')
      fd_str = ogr.FieldDefn(
          'field_string', defn.GetFieldDefn(str_idx).GetType()
      )
      fd_str.SetDefault("'c'")
      lyr.AlterFieldDefn(str_idx, fd_str, ogr.ALTER_DEFAULT_FLAG)
      self.assertEqual(
          lyr.GetLayerDefn()
          .GetFieldDefn(lyr.GetLayerDefn().GetFieldIndex('field_string'))
          .GetDefault(),
          "'c'",
      )

      int_idx = defn.GetFieldIndex('field_int')
      fd_int = ogr.FieldDefn('field_int', defn.GetFieldDefn(int_idx).GetType())
      fd_int.SetDefault(None)
      lyr.AlterFieldDefn(int_idx, fd_int, ogr.ALTER_DEFAULT_FLAG)
      self.assertIsNone(
          lyr.GetLayerDefn()
          .GetFieldDefn(lyr.GetLayerDefn().GetFieldIndex('field_int'))
          .GetDefault()
      )

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName('test')
      defn = lyr.GetLayerDefn()
      self.assertEqual(
          defn.GetFieldDefn(defn.GetFieldIndex('field_string')).GetDefault(),
          "'c'",
      )
      self.assertIsNone(
          defn.GetFieldDefn(defn.GetFieldIndex('field_int')).GetDefault()
      )

  def test_create_field_with_fid_name(self) -> None:
    # Upstream: test_ogr_sqlite_39
    db_path = str(self.vsimem_dir / 'fid_as_field.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test', geom_type=ogr.wkbNone, options=['FID=myfid'])
      lyr.CreateField(ogr.FieldDefn('str', ogr.OFTString))
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Wrong field type for myfid'),
      ):
        lyr.CreateField(ogr.FieldDefn('myfid', ogr.OFTString))

      self.assertEqual(
          lyr.CreateField(ogr.FieldDefn('myfid', ogr.OFTInteger)),
          ogr.OGRERR_NONE,
      )
      lyr.CreateField(ogr.FieldDefn('str2', ogr.OFTString))

      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('str', 'first string')
      feat.SetField('myfid', 10)
      feat.SetField('str2', 'second string')
      self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)
      self.assertEqual(feat.GetFID(), 10)

      feat2 = ogr.Feature(lyr.GetLayerDefn())
      feat2.SetField('str2', 'second string')
      self.assertEqual(lyr.CreateFeature(feat2), ogr.OGRERR_NONE)
      self.assertGreaterEqual(feat2.GetFID(), 0)
      self.assertEqual(feat2.GetField('myfid'), feat2.GetFID())

      feat2.SetField('str', 'foo')
      self.assertEqual(lyr.SetFeature(feat2), ogr.OGRERR_NONE)

      bad_feat = ogr.Feature(lyr.GetLayerDefn())
      bad_feat.SetFID(1)
      bad_feat.SetField('myfid', 10)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'Inconsistent values of FID and field of same name'
          ),
      ):
        lyr.CreateFeature(bad_feat)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'Inconsistent values of FID and field of same name'
          ),
      ):
        lyr.SetFeature(bad_feat)

      bad_feat.UnsetField('myfid')
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'Inconsistent values of FID and field of same name'
          ),
      ):
        lyr.SetFeature(bad_feat)

      # TODO: b/335317901 - Upstream GDAL bug in
      # OGRSQLiteTableLayer::RecomputeOrdinals() (ogrsqlitetablelayer.cpp):
      # when a column is both m_pszFIDColumn and a regular field ('myfid'),
      # RecomputeOrdinals() increments nCountFieldOrdinals without initializing
      # m_panFieldOrdinals[nIdx] from CPLMalloc. Ignoring 'myfid' avoids the
      # uninitialized m_panFieldOrdinals[1] read in GetNextRawFeature() across
      # all builds while m_iFIDAsRegularColumnIndex still populates the field.
      self.assertEqual(lyr.SetIgnoredFields(['myfid']), ogr.OGRERR_NONE)
      lyr.ResetReading()
      f = lyr.GetNextFeature()
      self.assertEqual(f.GetFID(), 10)
      self.assertEqual(f.GetField('str'), 'first string')
      self.assertEqual(f.GetField('str2'), 'second string')
      self.assertEqual(f.GetField('myfid'), 10)

  def test_dataset_transactions(self) -> None:
    # Upstream: test_ogr_sqlite_40
    db_path = str(self.vsimem_dir / 'ds_tx.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self.assertTrue(ds.TestCapability(ogr.ODsCTransactions))

      self.assertEqual(ds.StartTransaction(), ogr.OGRERR_NONE)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Transaction already'),
      ):
        ds.StartTransaction()

      lyr = ds.CreateLayer('test', geom_type=ogr.wkbPoint)
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
      self.assertEqual(ds.RollbackTransaction(), ogr.OGRERR_NONE)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Transaction not established'),
      ):
        ds.RollbackTransaction()

    with self._reopen(db_path, update=True) as ds:
      self.assertEqual(ds.GetLayerCount(), 0)
      self.assertEqual(ds.StartTransaction(), ogr.OGRERR_NONE)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Transaction already'),
      ):
        ds.StartTransaction()
      lyr = ds.CreateLayer('test', geom_type=ogr.wkbPoint)
      lyr.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
      self.assertEqual(ds.CommitTransaction(), ogr.OGRERR_NONE)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Transaction not established'),
      ):
        ds.CommitTransaction()

    with self._reopen(db_path, update=True) as ds:
      self.assertEqual(ds.GetLayerCount(), 1)
      lyr = ds.GetLayerByName('test')

      ds.StartTransaction()
      lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))
      lyr.ResetReading()
      self.assertIsNotNone(lyr.GetNextFeature())
      self.assertEqual(lyr.GetFeatureCount(), 1)
      ds.RollbackTransaction()
      self.assertEqual(lyr.GetFeatureCount(), 0)

      ds.StartTransaction()
      lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))
      lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))
      lyr.ResetReading()
      f1 = lyr.GetNextFeature()
      self.assertIsNotNone(f1)
      self.assertEqual(f1.GetFID(), 1)
      ds.CommitTransaction()
      # Cursor remains valid after CommitTransaction() in SQLite.
      f2 = lyr.GetNextFeature()
      self.assertIsNotNone(f2)
      self.assertEqual(f2.GetFID(), 2)
      self.assertEqual(lyr.GetFeatureCount(), 2)

      ds.StartTransaction()
      lyr2 = ds.CreateLayer('test2', geom_type=ogr.wkbPoint)
      lyr2.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
      feat2 = ogr.Feature(lyr2.GetLayerDefn())
      feat2.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(0 0)'))
      self.assertEqual(lyr2.CreateFeature(feat2), ogr.OGRERR_NONE)
      ds.CommitTransaction()

      ds.StartTransaction()
      feat2b = ogr.Feature(lyr2.GetLayerDefn())
      feat2b.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(0 0)'))
      self.assertEqual(lyr2.CreateFeature(feat2b), ogr.OGRERR_NONE)
      ds.CommitTransaction()
      self.assertEqual(lyr2.GetFeatureCount(), 2)

      ds.StartTransaction()
      lyr3 = ds.CreateLayer('test3', geom_type=ogr.wkbPoint)
      lyr3.CreateField(ogr.FieldDefn('foo', ogr.OFTString))
      feat3 = ogr.Feature(lyr3.GetLayerDefn())
      feat3.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(0 0)'))
      self.assertEqual(lyr3.CreateFeature(feat3), ogr.OGRERR_NONE)
      with ds.ExecuteSQL('SELECT 1'):
        pass
      feat3b = ogr.Feature(lyr3.GetLayerDefn())
      feat3b.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(0 0)'))
      self.assertEqual(lyr3.CreateFeature(feat3b), ogr.OGRERR_NONE)
      ds.CommitTransaction()
      self.assertEqual(lyr3.GetFeatureCount(), 2)

  def test_julian_day_floating_point_datetime(self) -> None:
    # Upstream: test_ogr_sqlite_41
    db_path = str(self.vsimem_dir / 'julianday.sqlite')
    with self.driver.CreateVector(db_path, options=['METADATA=NO']) as ds:
      ds.ExecuteSQL('CREATE TABLE test(a_date DATETIME)')
      ds.ExecuteSQL(
          'INSERT INTO test(a_date) '
          "VALUES (strftime('%J', '2015-04-30 12:34:56'))"
      )

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayer(0)
      feat = lyr.GetNextFeature()
      self.assertEqual(feat['a_date'], '2015/04/30 12:34:56')

  def test_execute_sql_heuristics_with_quotes_and_union(self) -> None:
    # Upstream: test_ogr_sqlite_42
    db_path = str(self.vsimem_dir / 'sql_heuristics.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      for layer_name in ('aab', 'with"quotes'):
        lyr = ds.CreateLayer(layer_name)
        lyr.CreateField(ogr.FieldDefn('id', ogr.OFTInteger))
        feat = ogr.Feature(lyr.GetLayerDefn())
        feat['id'] = 1
        lyr.CreateFeature(feat)

      for sql in (
          'SELECT id FROM aab',
          'SELECT id FROM "aab"',
          'SELECT id FROM "with""quotes"',
          'SELECT id FROM "with""quotes" UNION ALL SELECT id FROM aab',
      ):
        with self.subTest(sql=sql), ds.ExecuteSQL(sql) as sql_lyr:
          sql_lyr.SetAttributeFilter('id = 1')
          feat = sql_lyr.GetNextFeature()
          self.assertIsNotNone(feat)
          self.assertEqual(feat['id'], 1)

  def test_named_shared_memory_databases(self) -> None:
    # Upstream: test_ogr_sqlite_43
    uri = f'file:{self._testMethodName}_{id(self)}?mode=memory&cache=shared'
    with gdal.OpenEx(uri, gdal.OF_VECTOR | gdal.OF_UPDATE) as ds1:
      self.assertEqual(ds1.GetDriver().ShortName.lower(), DRIVER)
      lyr = ds1.CreateLayer('shared_tbl', geom_type=ogr.wkbNone)
      lyr.CreateField(ogr.FieldDefn('val', ogr.OFTString))
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat['val'] = 'hello'
      lyr.CreateFeature(feat)

      with gdal.OpenEx(uri, gdal.OF_VECTOR | gdal.OF_READONLY) as ds2:
        self.assertEqual(
            self._query_scalar(ds2, 'SELECT val FROM shared_tbl'), 'hello'
        )

  def test_list_types_round_trip(self) -> None:
    # Upstream: test_ogr_sqlite_44
    csvt_path = str(self.vsimem_dir / 'list_types.csvt')
    csv_path = str(self.vsimem_dir / 'list_types.csv')
    sqlite_path = str(self.vsimem_dir / 'list_types.sqlite')
    out_csv_path = str(self.vsimem_dir / 'list_types_out.csv')
    out_csvt_path = str(self.vsimem_dir / 'list_types_out.csvt')

    gdal.FileFromMemBuffer(
        csvt_path,
        'JsonStringList,JsonIntegerList,JsonInteger64List,JsonRealList,WKT\n',
    )
    gdal.FileFromMemBuffer(
        csv_path,
        'stringlist,intlist,int64list,reallist,WKT\n'
        '"[""a"",null]","[1]","[1234567890123]","[0.125]",\n',
    )

    with gdal.VectorTranslate(sqlite_path, csv_path, format=DRIVER):
      pass
    with self._reopen(sqlite_path) as ds:
      lyr = ds.GetLayer(0)
      defn = lyr.GetLayerDefn()
      feat = lyr.GetNextFeature()
      self.assertIsNotNone(feat)
      self.assertEqual(
          feat.GetFieldAsStringList(defn.GetFieldIndex('stringlist')), ['a', '']
      )
      self.assertEqual(
          feat.GetFieldAsIntegerList(defn.GetFieldIndex('intlist')), [1]
      )
      self.assertEqual(
          feat.GetFieldAsInteger64List(defn.GetFieldIndex('int64list')),
          [1234567890123],
      )
      self.assertEqual(
          feat.GetFieldAsDoubleList(defn.GetFieldIndex('reallist')), [0.125]
      )

    with gdal.VectorTranslate(
        out_csv_path,
        sqlite_path,
        format='CSV',
        layerCreationOptions=['CREATE_CSVT=YES', 'LINEFORMAT=LF'],
    ):
      pass

    csv_data = gcore_util.vsi_read_file_as_string(out_csv_path, max_size=10000)
    self.assertTrue(
        csv_data.startswith(
            'stringlist,intlist,int64list,reallist,wkt\n'
            '"[ ""a"", """" ]",[ 1 ],[ 1234567890123 ],[ 0.125'
        ),
        csv_data,
    )
    csvt_data = gcore_util.vsi_read_file_as_string(
        out_csvt_path, max_size=10000
    )
    self.assertTrue(
        csvt_data.startswith(
            'JSonStringList,JSonIntegerList,JSonInteger64List,JSonRealList'
        ),
        csvt_data,
    )

  def test_wal_and_readonly_open(self) -> None:
    # Upstream: test_ogr_sqlite_45
    db_path = self.tmp_dir / 'ogr_sqlite_45.db'
    bis_path = self.tmp_dir / 'ogr_sqlite_45_bis.db'
    wal_path = self.tmp_dir / 'ogr_sqlite_45.db-wal'
    shm_path = self.tmp_dir / 'ogr_sqlite_45.db-shm'
    bis_wal_path = self.tmp_dir / 'ogr_sqlite_45_bis.db-wal'
    bis_shm_path = self.tmp_dir / 'ogr_sqlite_45_bis.db-shm'

    with self.driver.CreateVector(str(db_path)) as ds:
      self.assertEqual(
          self._query_scalar(ds, 'PRAGMA journal_mode = WAL'), 'wal'
      )
      with ds.ExecuteSQL('SELECT * FROM sqlite_master'):
        pass
      self.assertTrue(wal_path.exists())
      shutil.copy(db_path, bis_path)
      shutil.copy(shm_path, bis_shm_path)
      shutil.copy(wal_path, bis_wal_path)
    self.assertFalse(wal_path.exists())

    with self._reopen(bis_path, update=False) as bis_ds:
      self.assertEqual(
          self._query_scalar(bis_ds, 'PRAGMA integrity_check'), 'ok'
      )
    self.assertFalse(bis_wal_path.exists())

  def test_spatial_filter_point_extent(self) -> None:
    # Upstream: test_ogr_spatialite_9 (on regular SQLite DB)
    db_path = str(self.vsimem_dir / 'point_extent.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('point', geom_type=ogr.wkbPoint)
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(1 2)'))
      lyr.CreateFeature(feat)
      with _spatial_filter(lyr, 1, 2, 1, 2):
        lyr.ResetReading()
        self.assertIsNotNone(lyr.GetNextFeature())

  def test_point_sql_check_srs(self) -> None:
    # Upstream: test_ogr_spatialite_point_sql_check_srs (pinned for Google3
    # where third_party/gdal builds without -DSQLITE_HAS_COLUMN_METADATA).
    db_path = str(self.vsimem_dir / 'point_sql_srs.sqlite')
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)

    with self.driver.CreateVector(db_path) as ds:
      has_col_meta = self._query_scalar(ds, 'SQLITE_HAS_COLUMN_METADATA()')
      self.assertEqual(has_col_meta, 0)
      self.assertIsNone(
          self.driver.GetMetadataItem('SQLITE_HAS_COLUMN_METADATA')
      )
      lyr = ds.CreateLayer('point', srs=srs, geom_type=ogr.wkbPoint)
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometryDirectly(ogr.CreateGeometryFromWkt('POINT(1 2)'))
      lyr.CreateFeature(feat)
      with ds.ExecuteSQL('SELECT * FROM point') as sql_lyr:
        self.assertEqual(sql_lyr.GetLayerDefn().GetGeomFieldCount(), 1)
        sql_srs = sql_lyr.GetSpatialRef()
        self.assertIsNone(sql_srs)

  def test_curve_geometries_round_trip(self) -> None:
    # Upstream: test_ogr_spatialite_11 (on non-SpatiaLite SQLite DB)
    db_path = str(self.vsimem_dir / 'curve_geoms.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self.assertTrue(ds.TestCapability(ogr.ODsCCurveGeometries))
      lyr = ds.CreateLayer('curve_tbl', geom_type=ogr.wkbCurve)
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometryDirectly(
          ogr.CreateGeometryFromWkt('CIRCULARSTRING (0 0,1 1,2 0)')
      )
      self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)

      lyr2 = ds.CreateLayer('multi_geom_tbl', geom_type=ogr.wkbNone)
      self.assertEqual(
          lyr2.CreateGeomField(ogr.GeomFieldDefn('foo', ogr.wkbCurvePolygon)),
          ogr.OGRERR_NONE,
      )

    with self._reopen(db_path) as ds:
      curve_lyr = ds.GetLayerByName('curve_tbl')
      self.assertEqual(curve_lyr.GetGeomType(), ogr.wkbCurve)
      read_feat = curve_lyr.GetNextFeature()
      self.assertIsNotNone(read_feat)
      self.assertEqual(
          read_feat.GetGeometryRef().ExportToWkt(),
          'CIRCULARSTRING (0 0,1 1,2 0)',
      )
      multi_lyr = ds.GetLayerByName('multi_geom_tbl')
      self.assertEqual(
          multi_lyr.GetLayerDefn().GetGeomFieldDefn(0).GetType(),
          ogr.wkbCurvePolygon,
      )

  def test_iterate_and_update(self) -> None:
    # Upstream: test_ogr_sqlite_iterate_and_update
    db_path = str(self.vsimem_dir / 'iter_update.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test')
      lyr.CreateField(ogr.FieldDefn('strfield'))
      for val in ('foo', 'bar'):
        feat = ogr.Feature(lyr.GetLayerDefn())
        feat['strfield'] = val
        lyr.CreateFeature(feat)

      for feat in lyr:
        feat['strfield'] += '_updated'
        lyr.SetFeature(feat)

      values = [feat['strfield'] for feat in lyr]
      self.assertEqual(values, ['foo_updated', 'bar_updated'])

  def test_unique_constraints(self) -> None:
    # Upstream: test_ogr_sqlite_unique
    db_path = str(self.vsimem_dir / 'unique.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test', geom_type=ogr.wkbNone)
      lyr.CreateField(ogr.FieldDefn('field_default', ogr.OFTString))
      fd_no_uniq = ogr.FieldDefn('field_no_unique', ogr.OFTString)
      fd_no_uniq.SetUnique(0)
      lyr.CreateField(fd_no_uniq)
      fd_uniq = ogr.FieldDefn('field_unique', ogr.OFTString)
      fd_uniq.SetUnique(1)
      lyr.CreateField(fd_uniq)

      defn = lyr.GetLayerDefn()
      self.assertFalse(defn.GetFieldDefn(0).IsUnique())
      self.assertFalse(defn.GetFieldDefn(1).IsUnique())
      self.assertTrue(defn.GetFieldDefn(2).IsUnique())

      statements = (
          (
              'CREATE TABLE IF NOT EXISTS "test2" ('
              '"fid" INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL,\n'
              '"field_default" TEXT, "field_no_unique" TEXT DEFAULT \'UNIQUE\','
              '"field_unique" TEXT UNIQUE,`field unique2` TEXT UNIQUE,'
              'field_unique3 TEXT UNIQUE, FIELD_UNIQUE_INDEX TEXT, '
              '`field unique index2`, "field_unique_index3" TEXT, '
              'NOT_UNIQUE TEXT, field4 TEXT,field5 TEXT,field6 TEXT,'
              'CONSTRAINT ignored_constraint CHECK (fid >= 0),'
              'CONSTRAINT field5_6_uniq UNIQUE (field5, field6),'
              'CONSTRAINT field4_uniq UNIQUE (field4))'
          ),
          'CREATE UNIQUE INDEX test2_unique_idx ON test2(field_unique_index)',
          (
              'CREATE UNIQUE INDEX test2_unique_idx2 '
              'ON test2(`field unique index2`)'
          ),
          (
              'CREATE UNIQUE INDEX test2_unique_idx3 '
              'ON test2("field_unique_index3")'
          ),
          'CREATE UNIQUE INDEX test2_unique_idx4 ON test2("NOT_UNIQUE", "fid")',
      )
      for stmt in statements:
        ds.ExecuteSQL(stmt)

    with self._reopen(db_path) as ds:
      defn1 = ds.GetLayerByName('test').GetLayerDefn()
      self.assertFalse(defn1.GetFieldDefn(0).IsUnique())
      self.assertFalse(defn1.GetFieldDefn(1).IsUnique())
      self.assertTrue(defn1.GetFieldDefn(2).IsUnique())

      defn2 = ds.GetLayerByName('test2').GetLayerDefn()
      expected_unique = (
          (0, False),
          (1, False),
          (2, True),
          (3, True),
          (4, True),
          (5, True),
          (6, True),
          (7, True),
          (8, False),
      )
      for idx, is_uniq in expected_unique:
        self.assertEqual(defn2.GetFieldDefn(idx).IsUnique(), is_uniq)
      self.assertTrue(
          defn2.GetFieldDefn(defn2.GetFieldIndex('field4')).IsUnique()
      )
      self.assertFalse(
          defn2.GetFieldDefn(defn2.GetFieldIndex('field5')).IsUnique()
      )

  def test_prelude_statements_attach_database(self) -> None:
    # Upstream: test_ogr_sqlite_prelude_statements
    spatialite_db = ogr_util.GetTestFilePath('sqlite/poly_spatialite.sqlite')
    self.assertTrue(pathlib.Path(spatialite_db).exists())
    with self._reopen(
        spatialite_db,
        open_options=[
            f"PRELUDE_STATEMENTS=ATTACH DATABASE '{spatialite_db}' AS other"
        ],
    ) as ds:
      with ds.ExecuteSQL(
          'SELECT * FROM poly JOIN other.poly USING (eas_id)'
      ) as sql_lyr:
        self.assertEqual(sql_lyr.GetFeatureCount(), 10)

  def test_integer_or_text_affinity(self) -> None:
    # Upstream: test_ogr_sqlite_integer_or_text
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE foo(c INTEGER_OR_TEXT)')
      ds.ExecuteSQL('INSERT INTO foo VALUES (5)')
      ds.ExecuteSQL("INSERT INTO foo VALUES ('five')")
      self.assertEqual(
          self._query_scalar(ds, 'SELECT typeof(c) FROM foo'), 'integer'
      )

      lyr = ds.GetLayerByName('foo')
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 1)
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTString
      )
      self._assert_field_values(lyr, 'c', ['5', 'five'])

  def test_view_column_type_inference(self) -> None:
    # Upstream: test_ogr_sqlite_view_type
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE t(c INTEGER)')
      ds.ExecuteSQL('CREATE TABLE u(d TEXT)')
      ds.ExecuteSQL(
          'CREATE VIEW v AS SELECT c FROM t UNION ALL SELECT NULL FROM u'
      )
      lyr = ds.GetLayerByName('v')
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 1)
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTInteger
      )
      ds.ExecuteSQL('INSERT INTO t VALUES(1)')
      self.assertEqual(lyr.GetNextFeature()['c'], 1)
      lyr.ResetReading()
      self.assertEqual(lyr.GetNextFeature()['c'], 1)

  def test_without_rowid_table(self) -> None:
    # Upstream: test_ogr_sqlite_without_rowid
    db_path = str(self.vsimem_dir / 'without_rowid.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      ds.ExecuteSQL(
          'CREATE TABLE t(key TEXT NOT NULL PRIMARY KEY, value TEXT) '
          'WITHOUT ROWID'
      )

    with self._reopen(db_path, update=True) as ds:
      lyr = ds.GetLayerByName('t')
      self.assertEqual(lyr.GetFIDColumn(), '')
      self.assertEqual(lyr.GetLayerDefn().GetFieldCount(), 2)

      feat = ogr.Feature(lyr.GetLayerDefn())
      feat['key'] = 'foo'
      feat['value'] = 'bar'
      self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)
      self.assertEqual(feat.GetFID(), -1)
      self.assertEqual(lyr.GetFeatureCount(), 1)

      read_feat = lyr.GetNextFeature()
      self.assertEqual(read_feat['key'], 'foo')
      self.assertEqual(read_feat['value'], 'bar')
      self.assertEqual(read_feat.GetFID(), 0)
      self.assertEqual(lyr.GetFeature(0)['key'], 'foo')

  def test_strict_table_mode(self) -> None:
    # Upstream: test_ogr_sqlite_strict
    self.assertIn(
        'STRICT',
        self.driver.GetMetadataItem('DS_LAYER_CREATIONOPTIONLIST') or '',
    )
    db_path = str(self.vsimem_dir / 'strict.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('t', options=['STRICT=YES'])
      _quick_create_fields(
          lyr,
          (
              ('int_field', ogr.OFTInteger),
              ('int64_field', ogr.OFTInteger64),
              ('text_field', ogr.OFTString),
              ('blob_field', ogr.OFTBinary),
          ),
      )

    with self._reopen(db_path, update=True) as ds:
      sql = self._query_scalar(
          ds, "SELECT sql FROM sqlite_master WHERE name='t'"
      )
      self.assertIn(') STRICT', sql)
      lyr = ds.GetLayerByName('t')
      _quick_create_fields(
          lyr,
          (
              ('real_field', ogr.OFTReal),
              ('datetime_field', ogr.OFTDateTime),
              ('date_field', ogr.OFTDate),
              ('time_field', ogr.OFTTime),
          ),
      )

    expected_types = (
        ogr.OFTInteger,
        ogr.OFTInteger64,
        ogr.OFTString,
        ogr.OFTBinary,
        ogr.OFTReal,
        ogr.OFTDateTime,
        ogr.OFTDate,
        ogr.OFTTime,
    )
    with self._reopen(db_path) as ds:
      defn = ds.GetLayerByName('t').GetLayerDefn()
      actual_types = [
          defn.GetFieldDefn(idx).GetType()
          for idx in range(defn.GetFieldCount())
      ]
      self.assertEqual(actual_types, list(expected_types))

  def test_cpl_vsil_use_temp_file_for_random_write(self) -> None:
    # Upstream: test_ogr_sqlite_CPL_VSIL_USE_TEMP_FILE_FOR_RANDOM_WRITE
    filename = str(self.vsimem_dir / 'random_write.db')
    with gdal.config_option('CPL_TMPDIR', '/i_do/not/exist'):
      with self.driver.CreateVector(filename) as ds:
        self.assertIsNotNone(ds)
    self.assertEqual(self.driver.Delete(filename), gdal.CE_None)

    temp_loc = str(self.vsimem_dir / 'temporary_location')
    with gdal.config_options({
        'CPL_TMPDIR': temp_loc,
        'CPL_VSIL_USE_TEMP_FILE_FOR_RANDOM_WRITE': 'FORCED',
    }):
      with self.driver.CreateVector(filename) as ds:
        self.assertIsNotNone(ds)
        self.assertIsNone(gdal.VSIStatL(filename))
        self.assertNotEmpty(gdal.ReadDir(temp_loc))
    self.assertIsNotNone(gdal.VSIStatL(filename))
    self.assertIsNone(gdal.ReadDir(temp_loc))

  def test_foreign_key_relationships(self) -> None:
    # Upstream: test_ogr_sqlite_relationships
    db_path = str(self.vsimem_dir / 'relationships.sqlite')
    with self.driver.CreateVector(db_path):
      pass

    with self._reopen(db_path, update=True) as ds:
      self.assertIsNone(ds.GetRelationshipNames())
      ds.ExecuteSQL(
          'CREATE TABLE test_relation_a('
          'artistid INTEGER PRIMARY KEY, artistname TEXT)'
      )
      ds.ExecuteSQL(
          'CREATE TABLE test_relation_b('
          'trackid INTEGER, trackname TEXT, trackartist INTEGER, '
          'FOREIGN KEY(trackartist) REFERENCES test_relation_a(artistid))'
      )

    with self._reopen(db_path, update=True) as ds:
      self.assertEqual(
          ds.GetRelationshipNames(), ['test_relation_a_test_relation_b']
      )
      self.assertIsNone(ds.GetRelationship('xxx'))
      rel = ds.GetRelationship('test_relation_a_test_relation_b')
      self.assertIsNotNone(rel)
      self.assertEqual(rel.GetName(), 'test_relation_a_test_relation_b')
      self.assertEqual(rel.GetLeftTableName(), 'test_relation_a')
      self.assertEqual(rel.GetRightTableName(), 'test_relation_b')
      self.assertEqual(rel.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(rel.GetType(), gdal.GRT_ASSOCIATION)
      self.assertEqual(rel.GetLeftTableFields(), ['artistid'])
      self.assertEqual(rel.GetRightTableFields(), ['trackartist'])
      self.assertEqual(rel.GetRelatedTableType(), 'features')

      ds.ExecuteSQL(
          'CREATE TABLE test_relation_c('
          'trackid INTEGER, trackname TEXT, trackartist INTEGER, '
          'trackartistname TEXT, '
          'FOREIGN KEY(trackartist, trackartistname) '
          'REFERENCES test_relation_a(artistid, artistname))'
      )

    with self._reopen(db_path, update=True) as ds:
      self.assertEqual(
          ds.GetRelationshipNames(),
          [
              'test_relation_a_test_relation_b',
              'test_relation_a_test_relation_c',
          ],
      )
      rel_c = ds.GetRelationship('test_relation_a_test_relation_c')
      self.assertIsNotNone(rel_c)
      self.assertEqual(rel_c.GetLeftTableName(), 'test_relation_a')
      self.assertEqual(rel_c.GetRightTableName(), 'test_relation_c')
      self.assertEqual(rel_c.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(rel_c.GetType(), gdal.GRT_ASSOCIATION)
      self.assertEqual(rel_c.GetLeftTableFields(), ['artistid', 'artistname'])
      self.assertEqual(
          rel_c.GetRightTableFields(), ['trackartist', 'trackartistname']
      )

      ds.ExecuteSQL(
          'CREATE TABLE test_relation_d('
          'trackid INTEGER, trackname TEXT, trackartist INTEGER, '
          'trackartistname TEXT, '
          'FOREIGN KEY(trackname) REFERENCES test_relation_b(trackname), '
          'FOREIGN KEY(trackartist, trackartistname) '
          'REFERENCES test_relation_a(artistid, artistname))'
      )
      ds.ExecuteSQL(
          'CREATE TABLE test_relation_e('
          'trackid INTEGER, trackname TEXT, trackartist INTEGER, '
          'FOREIGN KEY(trackartist) REFERENCES test_relation_a(artistid) '
          'ON DELETE CASCADE)'
      )

    with self._reopen(db_path) as ds:
      self.assertEqual(
          ds.GetRelationshipNames(),
          [
              'test_relation_a_test_relation_b',
              'test_relation_a_test_relation_c',
              'test_relation_a_test_relation_d',
              'test_relation_a_test_relation_e',
              'test_relation_b_test_relation_d_2',
          ],
      )
      rel_d1 = ds.GetRelationship('test_relation_a_test_relation_d')
      self.assertIsNotNone(rel_d1)
      self.assertEqual(rel_d1.GetLeftTableName(), 'test_relation_a')
      self.assertEqual(rel_d1.GetRightTableName(), 'test_relation_d')
      self.assertEqual(rel_d1.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(rel_d1.GetType(), gdal.GRT_ASSOCIATION)
      self.assertEqual(rel_d1.GetLeftTableFields(), ['artistid', 'artistname'])
      self.assertEqual(
          rel_d1.GetRightTableFields(), ['trackartist', 'trackartistname']
      )
      rel_d2 = ds.GetRelationship('test_relation_b_test_relation_d_2')
      self.assertIsNotNone(rel_d2)
      self.assertEqual(rel_d2.GetLeftTableName(), 'test_relation_b')
      self.assertEqual(rel_d2.GetRightTableName(), 'test_relation_d')
      self.assertEqual(rel_d2.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(rel_d2.GetType(), gdal.GRT_ASSOCIATION)
      self.assertEqual(rel_d2.GetLeftTableFields(), ['trackname'])
      self.assertEqual(rel_d2.GetRightTableFields(), ['trackname'])
      rel_e = ds.GetRelationship('test_relation_a_test_relation_e')
      self.assertIsNotNone(rel_e)
      self.assertEqual(rel_e.GetLeftTableName(), 'test_relation_a')
      self.assertEqual(rel_e.GetRightTableName(), 'test_relation_e')
      self.assertEqual(rel_e.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(rel_e.GetType(), gdal.GRT_COMPOSITE)
      self.assertEqual(rel_e.GetLeftTableFields(), ['artistid'])
      self.assertEqual(rel_e.GetRightTableFields(), ['trackartist'])

  def test_alter_relationships(self) -> None:
    # Upstream: test_ogr_sqlite_alter_relations
    db_path = str(self.vsimem_dir / 'alter_relations.sqlite')
    with self.driver.CreateVector(db_path):
      pass

    with self._reopen(db_path, update=True) as ds:
      rel = gdal.Relationship(
          'my_relationship', 'origin_table', 'dest_table', gdal.GRC_ONE_TO_MANY
      )
      rel.SetLeftTableFields(['o_pkey'])
      rel.SetRightTableFields(['dest_pkey'])

      self.assertFalse(ds.AddRelationship(rel))

      origin_lyr = ds.CreateLayer('origin_table', geom_type=ogr.wkbNone)
      _quick_create_fields(
          origin_lyr,
          (('o_pkey', ogr.OFTInteger), ('o_pkey2', ogr.OFTInteger)),
      )
      self.assertFalse(ds.AddRelationship(rel))

      dest_lyr = ds.CreateLayer('dest_table', geom_type=ogr.wkbNone)
      _quick_create_fields(
          dest_lyr,
          (
              ('id', ogr.OFTInteger),
              ('dest_pkey', ogr.OFTInteger),
              ('dest_pkey2', ogr.OFTInteger),
          ),
      )

      for pkey in (1, 2):
        feat = ogr.Feature(origin_lyr.GetLayerDefn())
        feat.SetField('o_pkey', pkey)
        self.assertEqual(origin_lyr.CreateFeature(feat), ogr.OGRERR_NONE)
      for row_id, dest_pkey in ((1, 1), (2, 1), (3, 2)):
        feat = ogr.Feature(dest_lyr.GetLayerDefn())
        feat.SetField('id', row_id)
        feat.SetField('dest_pkey', dest_pkey)
        self.assertEqual(dest_lyr.CreateFeature(feat), ogr.OGRERR_NONE)

      for bad_left in ([], ['o_pkey', 'another'], ['o_pkey_nope']):
        rel.SetLeftTableFields(bad_left)
        self.assertFalse(ds.AddRelationship(rel))
      rel.SetLeftTableFields(['o_pkey'])

      for bad_right in ([], ['dest_pkey', 'another'], ['dest_pkey_nope']):
        rel.SetRightTableFields(bad_right)
        self.assertFalse(ds.AddRelationship(rel))
      rel.SetRightTableFields(['dest_pkey'])

      # Unique index required on left key before AddRelationship succeeds.
      self.assertFalse(ds.AddRelationship(rel))
      ds.ExecuteSQL(
          'CREATE UNIQUE INDEX origin_table_o_pkey_idx ON origin_table(o_pkey)'
      )
      self.assertTrue(ds.AddRelationship(rel))
      self.assertCountEqual(
          ds.GetRelationshipNames(), ['origin_table_dest_table']
      )
      retrieved = ds.GetRelationship('origin_table_dest_table')
      self.assertEqual(retrieved.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(retrieved.GetType(), gdal.GRT_ASSOCIATION)
      self.assertEqual(retrieved.GetLeftTableFields(), ['o_pkey'])
      self.assertEqual(retrieved.GetRightTableFields(), ['dest_pkey'])
      self.assertEqual(retrieved.GetRelatedTableType(), 'features')
      self.assertEqual(retrieved.GetMappingTableName(), '')
      self.assertIsNone(retrieved.GetLeftMappingTableFields())
      self.assertIsNone(retrieved.GetRightMappingTableFields())

      # Re-adding after GetRelationship() populates m_osMapRelationships fails
      # cleanly.
      self.assertFalse(ds.AddRelationship(rel))

    with self._reopen(db_path, update=True) as ds:
      origin = ds.GetLayerByName('origin_table')
      self._assert_field_values(origin, 'o_pkey', [1, 2])
      dest = ds.GetLayerByName('dest_table')
      self._assert_field_values(dest, 'id', [1, 2, 3])
      self._assert_field_values(dest, 'dest_pkey', [1, 1, 2])

      for name in ('origin_table2', 'dest_table2'):
        l = ds.CreateLayer(name, geom_type=ogr.wkbNone)
        l.CreateField(
            ogr.FieldDefn(
                'o_pkey' if 'origin' in name else 'dest_pkey', ogr.OFTInteger
            )
        )
      for card in (
          gdal.GRC_ONE_TO_ONE,
          gdal.GRC_MANY_TO_MANY,
          gdal.GRC_MANY_TO_ONE,
      ):
        bad_rel = gdal.Relationship('bad', 'origin_table2', 'dest_table2', card)
        bad_rel.SetLeftTableFields(['o_pkey'])
        bad_rel.SetRightTableFields(['dest_pkey'])
        bad_rel.SetRelatedTableType('features')
        self.assertFalse(ds.AddRelationship(bad_rel))

      o3 = ds.CreateLayer('origin_table3', geom_type=ogr.wkbNone)
      o3.CreateField(ogr.FieldDefn('o_pkey', ogr.OFTInteger))
      d3 = ds.CreateLayer('dest_table3', geom_type=ogr.wkbNone)
      d3.CreateField(ogr.FieldDefn('dest_pkey', ogr.OFTInteger))
      ds.ExecuteSQL(
          'CREATE UNIQUE INDEX origin_table3_o_pkey_idx '
          'ON origin_table3(o_pkey)'
      )
      comp_rel = gdal.Relationship(
          'comp', 'origin_table3', 'dest_table3', gdal.GRC_ONE_TO_MANY
      )
      comp_rel.SetType(gdal.GRT_COMPOSITE)
      comp_rel.SetLeftTableFields(['o_pkey'])
      comp_rel.SetRightTableFields(['dest_pkey'])
      self.assertTrue(ds.AddRelationship(comp_rel))
      self.assertCountEqual(
          ds.GetRelationshipNames(),
          ['origin_table_dest_table', 'origin_table3_dest_table3'],
      )
      retrieved_comp = ds.GetRelationship('origin_table3_dest_table3')
      self.assertIsNotNone(retrieved_comp)
      self.assertEqual(retrieved_comp.GetType(), gdal.GRT_COMPOSITE)
      self.assertEqual(retrieved_comp.GetCardinality(), gdal.GRC_ONE_TO_MANY)
      self.assertEqual(retrieved_comp.GetLeftTableName(), 'origin_table3')
      self.assertEqual(retrieved_comp.GetRightTableName(), 'dest_table3')
      self.assertEqual(retrieved_comp.GetLeftTableFields(), ['o_pkey'])
      self.assertEqual(retrieved_comp.GetRightTableFields(), ['dest_pkey'])
      self.assertEqual(retrieved_comp.GetRelatedTableType(), 'features')

  def test_create_layer_names_with_parentheses(self) -> None:
    # Upstream: test_ogr_sqlite_create_layer_names_with_parenthesis
    db_path = str(self.vsimem_dir / 'parens.sqlite')
    with gdal.GetDriverByName('MEM').CreateVector('') as src_ds:
      src_ds.CreateLayer('foo(bar)')
      gdal.ErrorReset()
      with gdal.VectorTranslate(db_path, src_ds, format=DRIVER) as out_ds:
        self.assertIsNotNone(out_ds)
      self.assertEqual(gdal.GetLastErrorMsg(), '')

    with self._reopen(db_path) as ds:
      gdal.ErrorReset()
      self.assertIsNotNone(ds.GetLayerByName('foo(bar)'))
      self.assertEqual(gdal.GetLastErrorMsg(), '')
      self.assertIsNone(ds.GetLayerByName('bar(baz)'))
      self.assertEqual(gdal.GetLastErrorMsg(), '')

  def test_ogr_layer_extent_sql_function(self) -> None:
    # Upstream: test_ogr_sqlite_ogr_layer_Extent
    db_path = str(self.vsimem_dir / 'layer_extent.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('my_layer', geom_type=ogr.wkbLineString)
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometryDirectly(
          ogr.CreateGeometryFromWkt('LINESTRING (0 1,2 3)')
      )
      lyr.CreateFeature(feat)

      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Invalid argument type'),
      ):
        with ds.ExecuteSQL('SELECT ogr_layer_Extent(12)') as _:
          pass

      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'Unknown virtual table'),
      ):
        with ds.ExecuteSQL("SELECT ogr_layer_Extent('foo')") as _:
          pass

      # With exceptions disabled, invalid calls emit a CPLError and return NULL.
      for sql in (
          'SELECT ogr_layer_Extent(12)',
          "SELECT ogr_layer_Extent('foo')",
      ):
        with (
            gdal.ExceptionMgr(useExceptions=False),
            ogr.ExceptionMgr(useExceptions=False),
            gdal.quiet_errors(),
        ):
          gdal.ErrorReset()
          with ds.ExecuteSQL(sql) as sql_lyr:
            self.assertNotEqual(gdal.GetLastErrorMsg(), '')
            self.assertIsNotNone(sql_lyr)
            feat = sql_lyr.GetNextFeature()
            self.assertIsNotNone(feat)
            self.assertIsNone(feat.GetGeometryRef())
          gdal.ErrorReset()

      with ds.ExecuteSQL("SELECT ogr_layer_Extent('my_layer')") as sql_lyr:
        next_feat = sql_lyr.GetNextFeature()
        self.assertIsNotNone(next_feat)
        geom = next_feat.GetGeometryRef()
        self.assertIsNotNone(geom)
        self.assertEqual(geom.ExportToWkt(), 'POLYGON ((0 1,2 1,2 3,0 3,0 1))')

  def test_delete_layer_via_sql(self) -> None:
    # Upstream: test_ogr_sqlite_delete
    db_path = str(self.vsimem_dir / 'delete_layer.sqlite')
    with self.driver.CreateVector(db_path) as ds:
      self._populate_tpoly(ds)
      self.assertIsNotNone(ds.GetLayerByName('tpoly'))
      ds.ExecuteSQL('DELLAYER:tpoly')

    with self._reopen(db_path) as ds:
      self.assertIsNone(ds.GetLayerByName('tpoly'))

  def test_like_utf8(self) -> None:
    # Upstream: test_ogr_sqlite_like_utf8
    with self.driver.CreateVector(':memory:') as ds:
      lyr = ds.CreateLayer('test')
      lyr.CreateFeature(ogr.Feature(lyr.GetLayerDefn()))

      cases = (
          ("SELECT * FROM test WHERE 'e' LIKE 'E'", 1),
          ("SELECT * FROM test WHERE 'e' LIKE 'i'", 0),
          ("SELECT * FROM test WHERE 'é' LIKE 'É'", 1),
          ("SELECT * FROM test WHERE 'éx' LIKE 'Éxx' ESCAPE 'x'", 1),
          ("SELECT * FROM test WHERE NULL LIKE 'É'", 0),
          ("SELECT * FROM test WHERE 'é' LIKE NULL", 0),
          ("SELECT * FROM test WHERE 'é' LIKE 'É' ESCAPE NULL", 0),
          (
              (
                  "SELECT * FROM test WHERE 'é' LIKE 'É' "
                  "ESCAPE 'should be single char'"
              ),
              0,
          ),
      )
      for sql, expected_count in cases:
        with ds.ExecuteSQL(sql) as sql_lyr:
          self.assertEqual(sql_lyr.GetFeatureCount(), expected_count)

      ds.ExecuteSQL('PRAGMA case_sensitive_like = 1')
      with ds.ExecuteSQL("SELECT * FROM test WHERE 'e' LIKE 'E'") as sql_lyr:
        self.assertEqual(sql_lyr.GetFeatureCount(), 0)

      ds.ExecuteSQL('PRAGMA case_sensitive_like = 0')
      with ds.ExecuteSQL("SELECT * FROM test WHERE 'e' LIKE 'E'") as sql_lyr:
        self.assertEqual(sql_lyr.GetFeatureCount(), 1)

  def test_st_area_on_ellipsoid(self) -> None:
    # Upstream: test_ogr_sql_ST_Area_on_ellipsoid
    db_path = str(self.vsimem_dir / 'st_area_ellipsoid.sqlite')
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4258)
    with self.driver.CreateVector(db_path) as ds:
      with gdal.quiet_warnings():
        lyr = ds.CreateLayer('my_layer', srs=srs, options=['FORMAT=SPATIALITE'])
      geom_col = lyr.GetGeometryColumn()
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometryDirectly(
          ogr.CreateGeometryFromWkt('POLYGON((2 49,3 49,3 48,2 49))')
      )
      lyr.CreateFeature(feat)

      area_expected = 4068384291.907715
      self.assertAlmostEqual(
          self._query_scalar(
              ds, f'SELECT ST_Area({geom_col}, 1) FROM my_layer'
          ),
          area_expected,
          delta=area_expected * 1e-10,
      )
      area_default_srs = 4068384291.8911743
      self.assertAlmostEqual(
          self._query_scalar(
              ds,
              "SELECT ST_Area(ST_GeomFromText('POLYGON((2 49,3 49,3 48,2 49))'"
              ', -1), 1)',
          ),
          area_default_srs,
          delta=area_default_srs * 1e-10,
      )
      gdal.ErrorReset()
      with (
          gdal.quiet_warnings(),
          ds.ExecuteSQL(
              f'SELECT ST_Area({geom_col}, 0) FROM my_layer'
          ) as sql_lyr,
      ):
        self.assertIn('use_ellipsoid = 1', gdal.GetLastErrorMsg())
        next_feat = sql_lyr.GetNextFeature()
        self.assertAlmostEqual(
            next_feat.GetField(0), area_expected, delta=area_expected * 1e-10
        )
      self.assertIsNone(
          self._query_scalar(ds, 'SELECT ST_Area(null, 1) FROM my_layer')
      )

  def test_st_length_on_ellipsoid(self) -> None:
    # Upstream: test_ogr_sql_ST_Length_on_ellipsoid
    db_path = str(self.vsimem_dir / 'st_length_ellipsoid.sqlite')
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4258)
    with self.driver.CreateVector(db_path) as ds:
      with gdal.quiet_warnings():
        lyr = ds.CreateLayer('my_layer', srs=srs, options=['FORMAT=SPATIALITE'])
      geom_col = lyr.GetGeometryColumn()
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometryDirectly(
          ogr.CreateGeometryFromWkt('LINESTRING(2 49,3 49,3 48,2 49)')
      )
      lyr.CreateFeature(feat)

      length_expected = 317885.7863996293
      self.assertAlmostEqual(
          self._query_scalar(
              ds, f'SELECT ST_Length({geom_col}, 1) FROM my_layer'
          ),
          length_expected,
          delta=length_expected * 1e-10,
      )
      gdal.ErrorReset()
      with (
          gdal.quiet_warnings(),
          ds.ExecuteSQL(
              f'SELECT ST_Length({geom_col}, 0) FROM my_layer'
          ) as sql_lyr,
      ):
        self.assertIn('use_ellipsoid = 1', gdal.GetLastErrorMsg())
        next_feat = sql_lyr.GetNextFeature()
        self.assertAlmostEqual(
            next_feat.GetField(0),
            length_expected,
            delta=length_expected * 1e-10,
        )
      self.assertIsNone(
          self._query_scalar(ds, 'SELECT ST_Length(null, 1) FROM my_layer')
      )
      self.assertIsNone(
          self._query_scalar(ds, "SELECT ST_Length(X'FF', 1) FROM my_layer")
      )

  def test_stddev_functions(self) -> None:
    # Upstream: test_ogr_sqlite_stddev
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE test(v REAL)')
      ds.ExecuteSQL("INSERT INTO test VALUES (4),(NULL),('invalid'),(5)")
      with ds.ExecuteSQL(
          'SELECT STDDEV_POP(v), STDDEV_SAMP(v) FROM test'
      ) as sql_lyr:
        feat = sql_lyr.GetNextFeature()
        self.assertAlmostEqual(feat.GetField(0), 0.5, delta=1e-15)
        self.assertAlmostEqual(feat.GetField(1), 0.5**0.5, delta=1e-15)

  @parameterized.named_parameters(
      dict(testcase_name='empty', input_values=(), expected=None),
      dict(testcase_name='single', input_values=(1,), expected=1.0),
      dict(
          testcase_name='with_null', input_values=(2.5, None, 1), expected=1.75
      ),
      dict(
          testcase_name='three_values', input_values=(3, 2.2, 1), expected=2.2
      ),
  )
  def test_median_and_percentile_valid(
      self, input_values: tuple[Any, ...], expected: float | None
  ) -> None:
    # Upstream: test_ogr_sqlite_median
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE test(v)')
      for val in input_values:
        ds.ExecuteSQL(f'INSERT INTO test VALUES ({_format_sql_literal(val)})')
      for expr in (
          'MEDIAN(v)',
          'PERCENTILE(v, 50)',
          'PERCENTILE_CONT(v, 0.5)',
      ):
        actual = self._query_scalar(ds, f'SELECT {expr} FROM test')
        if expected is None:
          self.assertIsNone(actual)
        else:
          self.assertAlmostEqual(actual, expected)

  def test_median_invalid_type_raises(self) -> None:
    # Upstream: test_ogr_sqlite_median ([1, 'invalid'])
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE test(v)')
      ds.ExecuteSQL("INSERT INTO test VALUES (1),('invalid')")
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'1st argument to percentile\(\) is not numeric'
          ),
      ):
        with ds.ExecuteSQL('SELECT MEDIAN(v) FROM test') as _:
          pass

  @parameterized.named_parameters(
      dict(
          testcase_name='non_numeric',
          arg="'invalid'",
          expected_error=(
              r'2nd argument to percentile\(\) is not a number '
              r'between 0\.0 and 100\.0'
          ),
      ),
      dict(
          testcase_name='negative',
          arg='-0.1',
          expected_error=(
              r'2nd argument to percentile\(\) is not a number '
              r'between 0\.0 and 100\.0'
          ),
      ),
      dict(
          testcase_name='over_100',
          arg='100.1',
          expected_error=(
              r'2nd argument to percentile\(\) is not a number '
              r'between 0\.0 and 100\.0'
          ),
      ),
      dict(
          testcase_name='column_ref',
          arg='v',
          expected_error=(
              r'2nd argument to percentile\(\) is not the same '
              r'for all input rows'
          ),
      ),
  )
  def test_percentile_invalid_args_raise(
      self, arg: str, expected_error: str
  ) -> None:
    # Upstream: test_ogr_sqlite_percentile
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE test(v)')
      ds.ExecuteSQL('INSERT INTO test VALUES (5),(6),(4),(7),(3),(8),(2),(9)')
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, expected_error),
      ):
        with ds.ExecuteSQL(f'SELECT PERCENTILE(v, {arg}) FROM test') as _:
          pass

  @parameterized.named_parameters(
      dict(testcase_name='non_numeric', arg="'invalid'"),
      dict(testcase_name='negative', arg='-0.1'),
      dict(testcase_name='over_1', arg='1.1'),
  )
  def test_percentile_cont_invalid_args_raise(self, arg: str) -> None:
    # Upstream: test_ogr_sqlite_percentile_cont
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE test(v)')
      ds.ExecuteSQL('INSERT INTO test VALUES (5),(6),(4),(7),(3),(8),(2),(9)')
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError,
              r'2nd argument to percentile_cont\(\) is not a number '
              r'between 0\.0 and 1\.0',
          ),
      ):
        with ds.ExecuteSQL(f'SELECT PERCENTILE_CONT(v, {arg}) FROM test') as _:
          pass

  @parameterized.named_parameters(
      dict(testcase_name='empty', input_values=(), expected=None),
      dict(
          testcase_name='numbers', input_values=(1, 2, None, 3, 2), expected=2
      ),
      dict(
          testcase_name='strings',
          input_values=('foo', 'bar', 'baz', 'bar'),
          expected='bar',
      ),
      dict(
          testcase_name='mixed_prefer_str',
          input_values=(1, 'foo', 2, 'foo', 'bar'),
          expected='foo',
      ),
      dict(
          testcase_name='mixed_tie_str',
          input_values=(1, 'foo', 2, 'foo', 1),
          expected='foo',
      ),
  )
  def test_mode_function(
      self, input_values: tuple[Any, ...], expected: Any
  ) -> None:
    # Upstream: test_ogr_sqlite_mode
    with self.driver.CreateVector(':memory:') as ds:
      ds.ExecuteSQL('CREATE TABLE test(v)')
      for val in input_values:
        ds.ExecuteSQL(f'INSERT INTO test VALUES ({_format_sql_literal(val)})')
      self.assertEqual(
          self._query_scalar(ds, 'SELECT MODE(v) FROM test'), expected
      )

  def test_run_deferred_actions_before_start_transaction(self) -> None:
    # Upstream: test_ogr_sqlite_run_deferred_actions_before_start_transaction
    with self.driver.CreateVector(':memory:') as ds:
      lyr = ds.CreateLayer('test')
      ds.StartTransaction()
      ds.ExecuteSQL('INSERT INTO test VALUES (1, NULL)')
      ds.RollbackTransaction()
      ds.StartTransaction()
      ds.ExecuteSQL('INSERT INTO test VALUES (1, NULL)')
      ds.CommitTransaction()
      lyr.ResetReading()
      feat = lyr.GetNextFeature()
      self.assertIsNotNone(feat)
      self.assertEqual(feat.GetFID(), 1)

  @parameterized.named_parameters(
      dict(
          testcase_name='default_schema',
          schema_json=None,
          expected_types=_DEFAULT_SCHEMA_FIELD_TYPES,
          expected_names=None,
          expected_width_prec=None,
      ),
      dict(
          testcase_name='override_str_to_int',
          schema_json=(
              '{"layers":[{"name":"test_point",'
              '"fields":[{"name":"str","type":"Integer"}]}]}'
          ),
          expected_types=((ogr.OFTInteger, ogr.OFSTNone),)
          + _DEFAULT_SCHEMA_FIELD_TYPES[1:],
          expected_names=None,
          expected_width_prec=None,
      ),
      dict(
          testcase_name='full_schema_json_and_uuid_subtypes',
          schema_json=(
              '{"layers":[{"name":"test_point","schemaType":"Full",'
              '"fields":[{"name":"json_str","subType":"JSON",'
              '"newName":"json_str"},{"name":"uuid_str","subType":"UUID"}]}]}'
          ),
          expected_types=(
              (ogr.OFTString, ogr.OFSTJSON),
              (ogr.OFTString, ogr.OFSTUUID),
          ),
          expected_names=('json_str', 'uuid_str'),
          expected_width_prec=None,
      ),
      dict(
          testcase_name='width_and_precision',
          schema_json=(
              '{"layers":[{"name":"test_point",'
              '"fields":[{"name":"real","width":7,"precision":3}]}]}'
          ),
          expected_types=_DEFAULT_SCHEMA_FIELD_TYPES,
          expected_names=None,
          expected_width_prec=(2, 7, 3),
      ),
      dict(
          testcase_name='bool_and_int16_subtypes',
          schema_json=(
              '{"layers":[{"name":"test_point",'
              '"fields":[{"name":"int","subType":"Boolean"},'
              '{"name":"real","type":"Integer","subType":"Int16"}]}]}'
          ),
          expected_types=(
              (ogr.OFTString, ogr.OFSTNone),
              (ogr.OFTInteger, ogr.OFSTBoolean),
              (ogr.OFTInteger, ogr.OFSTInt16),
              *_DEFAULT_SCHEMA_FIELD_TYPES[3:],
          ),
          expected_names=None,
          expected_width_prec=None,
      ),
      dict(
          testcase_name='int_str_and_real_str',
          schema_json=(
              '{"layers":[{"name":"test_point",'
              '"fields":[{"name":"int_str","type":"Integer"},'
              '{"name":"real_str","type":"Real"}]}]}'
          ),
          expected_types=(
              *_DEFAULT_SCHEMA_FIELD_TYPES[:4],
              (ogr.OFTInteger, ogr.OFSTNone),
              (ogr.OFTReal, ogr.OFSTNone),
              *_DEFAULT_SCHEMA_FIELD_TYPES[6:],
          ),
          expected_names=None,
          expected_width_prec=None,
      ),
  )
  def test_schema_override_valid(
      self,
      schema_json: str | None,
      expected_types: tuple[tuple[int, int], ...],
      expected_names: tuple[str, ...] | None,
      expected_width_prec: tuple[int, int, int] | None,
  ) -> None:
    # Upstream: test_ogr_sqlite_schema_override
    db_path = self.tmp_dir / 'schema_override.db'
    with self.driver.CreateVector(str(db_path)) as ds:
      lyr = ds.CreateLayer('test_point')
      _quick_create_fields(
          lyr,
          (
              ('str', ogr.OFTString),
              ('int', ogr.OFTInteger),
              ('real', ogr.OFTReal),
              ('bool', ogr.OFTInteger),
              ('int_str', ogr.OFTString),
              ('real_str', ogr.OFTString),
              ('json_str', ogr.OFTString),
              ('uuid_str', ogr.OFTString),
          ),
      )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('str', '1')
      feat.SetField('int', 2)
      feat.SetField('real', 3.4)
      feat.SetField('bool', 1)
      feat.SetField('int_str', '2')
      feat.SetField('real_str', '3.4')
      feat.SetField('json_str', '{"key": "foo"}')
      feat.SetField('uuid_str', '123e4567-e89b-12d3-a456-426614174000')
      lyr.CreateFeature(feat)

    open_opts = [f'OGR_SCHEMA={schema_json}'] if schema_json else []
    names = expected_names or (
        'str',
        'int',
        'real',
        'bool',
        'int_str',
        'real_str',
        'json_str',
        'uuid_str',
    )
    with self._reopen(db_path, open_options=open_opts) as ds:
      lyr = ds.GetLayer(0)
      self.assertEqual(lyr.GetFeatureCount(), 1)
      defn = lyr.GetLayerDefn()
      feat = lyr.GetNextFeature()
      actual_types = [
          (
              feat.GetFieldDefnRef(i).GetType(),
              feat.GetFieldDefnRef(i).GetSubType(),
          )
          for i in range(defn.GetFieldCount())
      ]
      self.assertEqual(actual_types, list(expected_types))
      for idx in range(defn.GetFieldCount()):
        self.assertEqual(feat.GetFieldDefnRef(idx).GetName(), names[idx])
      if expected_width_prec is not None:
        idx, width, prec = expected_width_prec
        self.assertEqual(feat.GetFieldDefnRef(idx).GetWidth(), width)
        self.assertEqual(feat.GetFieldDefnRef(idx).GetPrecision(), prec)
      if 'int' in names:
        exp_int = (
            1
            if feat.GetFieldDefnRef('int').GetSubType() == ogr.OFSTBoolean
            else 2
        )
        self.assertEqual(feat.GetFieldAsInteger('int'), exp_int)
      if 'str' in names:
        self.assertEqual(feat.GetFieldAsString('str'), '1')
      if 'int_str' in names:
        self.assertEqual(feat.GetFieldAsInteger('int_str'), 2)
      if 'real_str' in names:
        self.assertAlmostEqual(feat.GetFieldAsDouble('real_str'), 3.4)
      if len(names) == 8:
        self.assertEqual(feat.GetFieldAsString('json_str'), '{"key": "foo"}')
        self.assertEqual(
            feat.GetFieldAsString('uuid_str'),
            '123e4567-e89b-12d3-a456-426614174000',
        )
      else:
        # TODO(schwehr): OGRSQLiteBaseDataSource::DealWithOgrSchemaOpenOption
        # calls DefaultApply without a callback to update m_panFieldOrdinals,
        # so schemaType="Full" reads stale column ordinals 0 and 1.
        self.assertEqual(feat.GetFieldAsString('json_str'), '1')
        self.assertEqual(feat.GetFieldAsString('uuid_str'), '2')

  @parameterized.named_parameters(
      dict(
          testcase_name='invalid_type',
          schema_json=(
              '{"layers":[{"name":"test_point",'
              '"fields":[{"name":"str","type":"xxxxx"}]}]}'
          ),
          expected_error=r'Unsupported field type: xxxxx for field str',
      ),
      dict(
          testcase_name='invalid_field',
          schema_json=(
              '{"layers":[{"name":"test_point",'
              '"fields":[{"name":"xxxxx","type":"String","newName":"new"}]}]}'
          ),
          expected_error=r'Field xxxxx not found',
      ),
      dict(
          testcase_name='invalid_layer',
          schema_json=(
              '{"layers":[{"name":"xxxxx",'
              '"fields":[{"name":"str","type":"String"}]}]}'
          ),
          expected_error=r'Layer xxxxx not found',
      ),
  )
  def test_schema_override_invalid_raises(
      self, schema_json: str, expected_error: str
  ) -> None:
    # Upstream: test_ogr_sqlite_schema_override (error cases)
    db_path = self.tmp_dir / 'schema_override_err.db'
    with self.driver.CreateVector(str(db_path)) as ds:
      lyr = ds.CreateLayer('test_point')
      lyr.CreateField(ogr.FieldDefn('str', ogr.OFTString))

    open_opts = [f'OGR_SCHEMA={schema_json}']
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(RuntimeError, expected_error),
    ):
      with self._reopen(db_path, open_options=open_opts) as _:
        pass

  @parameterized.parameters(False, True)
  def test_field_operations_rollback(self, start_transaction: bool) -> None:
    # Upstream: test_ogr_sqlite_field_operations_rollback
    db_path = str(self.vsimem_dir / 'field_ops_rollback.db')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer('test', options=['GEOMETRY_NAME=geom'])
      _quick_create_fields(
          lyr, (('fld1', ogr.OFTString), ('fld2', ogr.OFTString))
      )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('fld1', 'value1')
      feat.SetField('fld2', 'value2')
      self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)
      del feat
      fld1 = lyr.GetLayerDefn().GetFieldDefn(0)
      fld2 = lyr.GetLayerDefn().GetFieldDefn(1)

      def verify_restored() -> None:
        self.assertEqual(lyr.GetGeometryColumn(), 'geom')
        self.assertEqual(lyr.GetLayerDefn().GetGeomFieldCount(), 1)
        self.assertEqual(_get_field_names(lyr), ['fld1', 'fld2'])
        self.assertEqual(fld1.GetName(), 'fld1')
        self.assertEqual(fld2.GetName(), 'fld2')

      self._tx_begin(ds, start_transaction)
      lyr.DeleteField(0)
      self.assertEqual(_get_field_names(lyr), ['fld2'])
      self._tx_rollback(ds, start_transaction)
      verify_restored()

      self._tx_begin(ds, start_transaction)
      lyr.DeleteField(1)
      self.assertEqual(_get_field_names(lyr), ['fld1'])
      self._tx_rollback(ds, start_transaction)
      verify_restored()

      self._tx_begin(ds, start_transaction)
      lyr.AlterFieldDefn(
          0, ogr.FieldDefn('fld1_renamed', ogr.OFTInteger), ogr.ALTER_ALL_FLAG
      )
      self.assertEqual(_get_field_names(lyr), ['fld1_renamed', 'fld2'])
      self.assertEqual(
          lyr.GetLayerDefn().GetFieldDefn(0).GetType(), ogr.OFTInteger
      )
      self._tx_rollback(ds, start_transaction)
      verify_restored()

      self._tx_begin(ds, start_transaction)
      lyr.CreateField(ogr.FieldDefn('fld3', ogr.OFTInteger))
      self.assertEqual(_get_field_names(lyr), ['fld1', 'fld2', 'fld3'])
      self._tx_rollback(ds, start_transaction)
      verify_restored()

      self._tx_begin(ds, start_transaction)
      lyr.DeleteField(0)
      lyr.CreateField(ogr.FieldDefn('fld3', ogr.OFTInteger))
      lyr.AlterFieldDefn(
          0, ogr.FieldDefn('fld2_renamed', ogr.OFTInteger), ogr.ALTER_ALL_FLAG
      )
      self.assertEqual(_get_field_names(lyr), ['fld2_renamed', 'fld3'])
      self._tx_rollback(ds, start_transaction)
      verify_restored()

  def test_field_operations_savepoint_rollback(self) -> None:
    # Upstream: test_ogr_sqlite_field_operations_savepoint_rollback
    db_path = str(self.vsimem_dir / 'savepoint_rollback.db')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer(
          'test_rollback_with_savepoint', options=['GEOMETRY_NAME=geom']
      )
      _quick_create_fields(
          lyr, (('fld1', ogr.OFTString), ('fld2', ogr.OFTString))
      )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('fld1', 'value1')
      feat.SetField('fld2', 'value2')
      lyr.CreateFeature(feat)
      del feat
      fld1 = lyr.GetLayerDefn().GetFieldDefn(0)
      fld2 = lyr.GetLayerDefn().GetFieldDefn(1)

      def assert_fields_intact() -> None:
        self.assertEqual(_get_field_names(lyr), ['fld1', 'fld2'])
        self.assertEqual(fld1.GetName(), 'fld1')
        self.assertEqual(fld2.GetName(), 'fld2')

      ds.ExecuteSQL('SAVEPOINT test_savepoint1')
      lyr.DeleteField(0)
      self.assertEqual(_get_field_names(lyr), ['fld2'])
      ds.ExecuteSQL('ROLLBACK test_savepoint1')
      assert_fields_intact()
      ds.ExecuteSQL('ROLLBACK')

      ds.ExecuteSQL('SAVEPOINT test_savepoint2')
      lyr.DeleteField(0)
      ds.ExecuteSQL('SAVEPOINT test_savepoint3')
      lyr.DeleteField(0)
      self.assertEmpty(_get_field_names(lyr))
      ds.ExecuteSQL('ROLLBACK test_savepoint3')
      self.assertEqual(_get_field_names(lyr), ['fld2'])
      ds.ExecuteSQL('ROLLBACK test_savepoint2')
      assert_fields_intact()
      ds.ExecuteSQL('ROLLBACK')

      ds.ExecuteSQL('SAVEPOINT test_savepoint5')
      lyr.DeleteField(0)
      ds.ExecuteSQL('SAVEPOINT test_savepoint6')
      lyr.DeleteField(0)
      ds.ExecuteSQL('ROLLBACK test_savepoint5')
      assert_fields_intact()
      ds.ExecuteSQL('ROLLBACK')

      ds.ExecuteSQL('SAVEPOINT test_savepoint7')
      lyr.DeleteField(0)
      ds.ExecuteSQL('SAVEPOINT test_savepoint8')
      lyr.DeleteField(0)
      ds.ExecuteSQL('ROLLBACK')
      assert_fields_intact()

      ds.ExecuteSQL('SAVEPOINT test_savepoint9')
      lyr.DeleteField(0)
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(
              RuntimeError, r'Savepoint test_savepointXXX not found'
          ),
      ):
        ds.ExecuteSQL('ROLLBACK test_savepointXXX')
      ds.ExecuteSQL('ROLLBACK test_savepoint9')
      ds.ExecuteSQL('ROLLBACK')
      assert_fields_intact()

  @parameterized.parameters(False, True)
  def test_field_operations_savepoint_rollback_in_transaction(
      self, start_transaction: bool
  ) -> None:
    # Upstream: test_ogr_sqlite_field_operations_savepoint_rollback (outer tx)
    db_path = str(self.vsimem_dir / 'savepoint_rollback_tx.db')
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer(
          'test_rollback_with_savepoint', options=['GEOMETRY_NAME=geom']
      )
      _quick_create_fields(
          lyr, (('fld1', ogr.OFTString), ('fld2', ogr.OFTString))
      )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetField('fld1', 'value1')
      feat.SetField('fld2', 'value2')
      lyr.CreateFeature(feat)
      del feat
      fld1 = lyr.GetLayerDefn().GetFieldDefn(0)
      fld2 = lyr.GetLayerDefn().GetFieldDefn(1)

      self._tx_begin(ds, start_transaction)
      lyr.DeleteField(0)
      ds.ExecuteSQL('SAVEPOINT test_savepoint10')
      self._tx_rollback(ds, start_transaction)
      self.assertEqual(_get_field_names(lyr), ['fld1', 'fld2'])
      self.assertEqual(fld1.GetName(), 'fld1')
      self.assertEqual(fld2.GetName(), 'fld2')

  @parameterized.product(
      auto_begin_transaction=(False, True),
      start_transaction=(False, True),
      savepoint_case=(
          ((1,), (), ['fld3']),
          ((2,), (), ['fld3']),
          ((3,), (), ['fld3']),
          ((4,), (), ['fld3']),
          ((), (1,), ['fld1', 'fld2', 'fld3', 'fld4', 'fld5']),
          ((), (2,), ['fld1', 'fld3', 'fld4', 'fld5']),
          ((), (3,), ['fld1', 'fld3', 'fld5']),
          ((), (4,), ['fld3', 'fld5']),
      ),
  )
  def test_field_operations_savepoint_release(
      self,
      auto_begin_transaction: bool,
      start_transaction: bool,
      savepoint_case: tuple[tuple[int, ...], tuple[int, ...], list[str]],
  ) -> None:
    # Upstream: test_ogr_sqlite_field_operations_savepoint_release
    release_to, rollback_to, expected = savepoint_case
    db_path = str(self.vsimem_dir / 'savepoint_release.db')
    layer_name = 'svp_layer'
    with self.driver.CreateVector(db_path) as ds:
      lyr = ds.CreateLayer(layer_name, options=['GEOMETRY_NAME=geom'])
      for idx in range(1, 6):
        lyr.CreateField(ogr.FieldDefn(f'fld{idx}', ogr.OFTString))
      feat = ogr.Feature(lyr.GetLayerDefn())
      for idx in range(1, 6):
        feat.SetField(f'fld{idx}', f'value{idx}')
      lyr.CreateFeature(feat)
      del feat

      if auto_begin_transaction:
        self._tx_begin(ds, start_transaction)

      ds.ExecuteSQL('SAVEPOINT test_savepoint1')
      lyr.DeleteField(1)
      ds.ExecuteSQL('SAVEPOINT test_savepoint2')
      lyr.DeleteField(2)
      ds.ExecuteSQL('SAVEPOINT test_savepoint3')
      lyr.DeleteField(0)
      ds.ExecuteSQL('SAVEPOINT test_savepoint4')
      lyr.DeleteField(1)

      for sp_idx in release_to:
        ds.ExecuteSQL(f'RELEASE test_savepoint{sp_idx}')
      for sp_idx in rollback_to:
        ds.ExecuteSQL(f'ROLLBACK TO test_savepoint{sp_idx}')
      for sp_idx in release_to:
        with (
            gdal.quiet_errors(),
            self.assertRaisesRegex(
                RuntimeError, f'Savepoint test_savepoint{sp_idx} not found'
            ),
        ):
          ds.ExecuteSQL(f'ROLLBACK test_savepoint{sp_idx}')

      if auto_begin_transaction or 1 not in release_to:
        self._tx_commit(ds, start_transaction)

    with self._reopen(db_path) as ds:
      lyr = ds.GetLayerByName(layer_name)
      self.assertEqual(lyr.GetGeometryColumn(), 'geom')
      self.assertEqual(_get_field_names(lyr), expected)

  @parameterized.named_parameters(
      dict(
          testcase_name='spatialite3',
          fixture='sqlite/poly_spatialite.sqlite',
          expected_srs_name=None,
          expected_err=r'SpatiaLite DB found, but updating tables disabled',
      ),
      dict(
          testcase_name='spatialite4',
          fixture='sqlite/poly_spatialite4.sqlite',
          expected_srs_name='OSGB 1936 / British National Grid',
          expected_err=r'SpatiaLite v4 DB found, but updating tables disabled',
      ),
  )
  def test_read_spatialite_databases_readonly(
      self,
      fixture: str,
      expected_srs_name: str | None,
      expected_err: str,
  ) -> None:
    # Upstream: test_ogr_sqlite_28/28a/28b & test_ogr_spatialite_2 (readonly)
    # Note: test_ogrsf binary is excluded from Google3's //third_party/gdal.
    filepath = ogr_util.GetTestFilePath(fixture)
    self.assertTrue(pathlib.Path(filepath).exists())
    expected_extent = (478315.53125, 481645.3125, 4762880.5, 4765610.5)
    with self._reopen(filepath, update=False) as ds:
      self.assertEqual(self._query_scalar(ds, 'PRAGMA integrity_check'), 'ok')
      lyr = ds.GetLayerByName('poly')
      self.assertIsNotNone(lyr)
      self.assertEqual(lyr.GetFeatureCount(), 10)
      self.assertTrue(lyr.TestCapability(ogr.OLCStringsAsUTF8))
      self.assertTrue(lyr.TestCapability(ogr.OLCFastSpatialFilter))
      self.assertTrue(lyr.TestCapability(ogr.OLCFastFeatureCount))
      got_srs = lyr.GetSpatialRef()
      if expected_srs_name is None:
        self.assertIsNone(got_srs)
      else:
        self.assertIsNotNone(got_srs)
        self.assertEqual(got_srs.GetName(), expected_srs_name)

      # Verify both initial R-Tree extent read and cached extent lookup.
      for _ in range(2):
        extent = lyr.GetExtent(force=False)
        for got_coord, exp_coord in zip(extent, expected_extent):
          self.assertAlmostEqual(got_coord, exp_coord, delta=1e-4)

      with _spatial_filter(lyr, 479505, 4762819, 480526, 4763195):
        self.assertEqual(lyr.GetFeatureCount(), 1)
        self._assert_field_values(lyr, 'EAS_ID', [158])

      for sql in (
          'SELECT * FROM poly',
          'SELECT * FROM poly WHERE 1=1',
          'SELECT * FROM poly ORDER BY eas_id',
          'SELECT * FROM poly WHERE 1=1 ORDER BY eas_id',
      ):
        with ds.ExecuteSQL(sql) as sql_lyr:
          self.assertEqual(sql_lyr.GetFeatureCount(), 10)
          self.assertTrue(sql_lyr.TestCapability(ogr.OLCFastSpatialFilter))
          with _spatial_filter(sql_lyr, 479505, 4762819, 480526, 4763195):
            self.assertEqual(sql_lyr.GetFeatureCount(), 1)
            self._assert_field_values(sql_lyr, 'EAS_ID', [158])

    # Opening SpatiaLite DBs in update mode fails without libspatialite.
    writable_copy = self.tmp_dir / pathlib.Path(filepath).name
    shutil.copy(filepath, writable_copy)
    os.chmod(writable_copy, 0o644)
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(RuntimeError, expected_err),
    ):
      with self._reopen(writable_copy, update=True) as _:
        pass

  def test_spatial_views_via_views_geometry_columns(self) -> None:
    # Upstream: test_ogr_spatialite_6 & test_ogr_spatialite_8 (views read path)
    db_path = self.tmp_dir / 'spatial_views.db'
    srs = osr.SpatialReference()
    srs.ImportFromEPSG(4326)
    with self.driver.CreateVector(str(db_path)) as ds:
      with gdal.quiet_warnings():
        lyr = ds.CreateLayer(
            'regular_layer',
            geom_type=ogr.wkbPoint,
            srs=srs,
            options=['FORMAT=SPATIALITE', 'LAUNDER=NO'],
        )
      lyr.CreateField(ogr.FieldDefn("int'col", ogr.OFTInteger))
      lyr.CreateField(ogr.FieldDefn('realcol', ogr.OFTReal))
      for val_int, val_real, wkt in (
          (12, 34.56, 'POINT(2 49)'),
          (34, 56.78, 'POINT(3 50)'),
      ):
        feat = ogr.Feature(lyr.GetLayerDefn())
        feat.SetField(0, val_int)
        feat.SetField(1, val_real)
        feat.SetGeometryDirectly(ogr.CreateGeometryFromWkt(wkt))
        lyr.CreateFeature(feat)
      del feat

      with gdal.quiet_warnings():
        multi_lyr = ds.CreateLayer(
            'multi_base',
            geom_type=ogr.wkbPoint,
            srs=srs,
            options=[
                'FORMAT=SPATIALITE',
                'GEOMETRY_NAME=geom1',
                'LAUNDER=NO',
            ],
        )
        geom2_defn = ogr.GeomFieldDefn('geom2', ogr.wkbPoint)
        geom2_defn.SetSpatialRef(srs)
        multi_lyr.CreateGeomField(geom2_defn)
      multi_lyr.CreateField(ogr.FieldDefn('tag', ogr.OFTString))
      for tag, wkt1, wkt2 in (
          ('first', 'POINT(10 20)', 'POINT(100 20)'),
          ('second', 'POINT(11 21)', 'POINT(101 21)'),
      ):
        mfeat = ogr.Feature(multi_lyr.GetLayerDefn())
        mfeat.SetField('tag', tag)
        mfeat.SetGeomFieldDirectly(0, ogr.CreateGeometryFromWkt(wkt1))
        mfeat.SetGeomFieldDirectly(1, ogr.CreateGeometryFromWkt(wkt2))
        multi_lyr.CreateFeature(mfeat)
      del mfeat

    # Convert metadata tables to SpatiaLite v4 schema with
    # views_geometry_columns so OGRSQLiteDataSource::Open exercises
    # OGRSQLiteViewLayer for single- and multi-geometry views.
    with contextlib.closing(sqlite3.connect(db_path)) as conn:
      with conn:
        conn.execute('DROP TABLE geometry_columns')
        conn.execute(
            'CREATE TABLE geometry_columns ('
            'f_table_name TEXT, f_geometry_column TEXT, '
            'geometry_type INTEGER, coord_dimension INTEGER, srid INTEGER, '
            'spatial_index_enabled INTEGER)'
        )
        conn.executemany(
            'INSERT INTO geometry_columns VALUES (?, ?, 1, 2, 4326, 0)',
            (
                ('regular_layer', 'geometry'),
                ('multi_base', 'geom1'),
                ('multi_base', 'geom2'),
            ),
        )
        conn.execute(
            'CREATE TABLE views_geometry_columns ('
            'view_name TEXT, view_geometry TEXT, view_rowid TEXT, '
            'f_table_name TEXT, f_geometry_column TEXT, read_only INTEGER)'
        )
        conn.execute(
            'CREATE VIEW view_of_regular_layer AS '
            'SELECT OGC_FID AS pk_id, GEOMETRY AS the_geom, '
            '"int\'col", realcol FROM regular_layer'
        )
        conn.execute(
            'CREATE VIEW view_test_geom1 AS '
            'SELECT OGC_FID AS rowid_col, geom1, tag FROM multi_base'
        )
        conn.execute(
            'CREATE VIEW view_test_geom2 AS '
            'SELECT OGC_FID AS rowid_col, geom2, tag FROM multi_base'
        )
        conn.executemany(
            'INSERT INTO views_geometry_columns VALUES (?, ?, ?, ?, ?, 1)',
            (
                (
                    'view_of_regular_layer',
                    'the_geom',
                    'pk_id',
                    'regular_layer',
                    'geometry',
                ),
                (
                    'view_test_geom1',
                    'geom1',
                    'rowid_col',
                    'multi_base',
                    'geom1',
                ),
                (
                    'view_test_geom2',
                    'geom2',
                    'rowid_col',
                    'multi_base',
                    'geom2',
                ),
            ),
        )

    with self._reopen(db_path) as ds:
      base_lyr = ds.GetLayerByName('regular_layer')
      view_lyr = ds.GetLayerByName('view_of_regular_layer')
      self.assertIsNotNone(view_lyr)
      self.assertEqual(view_lyr.GetFIDColumn(), 'pk_id')
      self.assertEqual(view_lyr.GetGeometryColumn(), 'the_geom')
      self.assertEqual(
          view_lyr.GetLayerDefn().GetFieldDefn(0).GetName(), "int'col"
      )
      self.assertEqual(view_lyr.GetGeomType(), base_lyr.GetGeomType())
      self.assertEqual(view_lyr.GetFeatureCount(), base_lyr.GetFeatureCount())
      self.assertIsSame(
          view_lyr.GetSpatialRef(),
          base_lyr.GetSpatialRef(),
          options=['IGNORE_DATA_AXIS_TO_SRS_AXIS_MAPPING=YES'],
      )
      feat = view_lyr.GetFeature(2)
      self.assertEqual(feat.GetFieldAsInteger(0), 34)
      self.assertAlmostEqual(feat.GetFieldAsDouble(1), 56.78)

      with (
          _attribute_filter(view_lyr, '"int\'col" = 34'),
          _spatial_filter(view_lyr, 2.5, 49.5, 3.5, 50.5),
      ):
        filtered = view_lyr.GetNextFeature()
        self.assertIsNotNone(filtered)
        self.assertEqual(filtered.GetFID(), 2)
        self.assertEqual(
            filtered.GetGeometryRef().ExportToWkt(), 'POINT (3 50)'
        )

      for view_name, geom_col, expected_wkt, filter_rect in (
          (
              'view_test_geom1',
              'geom1',
              'POINT (11 21)',
              (10.5, 20.5, 11.5, 21.5),
          ),
          (
              'view_test_geom2',
              'geom2',
              'POINT (101 21)',
              (100.5, 20.5, 101.5, 21.5),
          ),
      ):
        mview = ds.GetLayerByName(view_name)
        self.assertIsNotNone(mview)
        self.assertEqual(mview.GetFIDColumn(), 'rowid_col')
        self.assertEqual(mview.GetGeometryColumn(), geom_col)
        self.assertEqual(mview.GetGeomType(), ogr.wkbPoint)
        self.assertEqual(mview.GetFeatureCount(), 2)
        with _spatial_filter(mview, *filter_rect):
          self.assertEqual(mview.GetFeatureCount(), 1)
          mfeat = mview.GetNextFeature()
          self.assertIsNotNone(mfeat)
          self.assertEqual(mfeat.GetField('tag'), 'second')
          self.assertEqual(mfeat.GetGeometryRef().ExportToWkt(), expected_wkt)

  def test_sql_first_geometry_null(self) -> None:
    # Upstream: test_ogr_sql_sql_first_geom_null
    filepath = ogr_util.GetTestFilePath('sqlite/first_geometry_null.db')
    self.assertTrue(pathlib.Path(filepath).exists())
    with self._reopen(filepath) as ds:
      lyr = ds.GetLayerByName('test')
      first = lyr.GetNextFeature()
      self.assertIsNone(first.GetGeometryRef())
      second = lyr.GetNextFeature()
      self.assertIsNotNone(second.GetGeometryRef())

      with ds.ExecuteSQL('SELECT ST_Buffer(geom,0.1) FROM test') as sql_lyr:
        self.assertEqual(sql_lyr.GetGeometryColumn(), 'ST_Buffer(geom,0.1)')
        f1 = sql_lyr.GetNextFeature()
        self.assertIsNotNone(f1)
        self.assertIsNone(f1.GetGeometryRef())
        f2 = sql_lyr.GetNextFeature()
        self.assertIsNotNone(f2)
        buffered = f2.GetGeometryRef()
        self.assertIsNotNone(buffered)
        self.assertEqual(buffered.GetGeometryType(), ogr.wkbMultiPolygon)

      with ds.ExecuteSQL('SELECT ST_Buffer(geom,0.1), * FROM test') as sql_lyr:
        self.assertEqual(sql_lyr.GetGeometryColumn(), 'ST_Buffer(geom,0.1)')

  def test_sql_dump_format_gating(self) -> None:
    # Upstream: test_ogr_spatialite_12
    # ENABLE_SQL_SQLITE_FORMAT is disabled in Google3's //third_party/gdal.
    self.assertIsNone(self.driver.GetMetadataItem('ENABLE_SQL_SQLITE_FORMAT'))
    filepath = ogr_util.GetTestFilePath('sqlite/poly_spatialite.sqlite.sql')
    self.assertTrue(pathlib.Path(filepath).exists())
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(RuntimeError, r'not recognized'),
    ):
      with gdal.OpenEx(filepath, gdal.OF_VECTOR) as _:
        pass

  def test_spatialite_creation_disabled_pinned(self) -> None:
    # Pin HAVE_SPATIALITE disabled behavior in Google3 BUILD
    # (ogr_sqlite_17..19_bis, 28c, ogr_spatialite_4, 5, 10).
    layer_lco = self.driver.GetMetadataItem(gdal.DMD_CREATIONOPTIONLIST) or ''
    layer_create_lco = (
        self.driver.GetMetadataItem('DS_LAYER_CREATIONOPTIONLIST') or ''
    )
    self.assertNotIn("Option name='SPATIALITE'", layer_lco)
    self.assertNotIn('<Value>SPATIALITE</Value>', layer_create_lco)
    self.assertNotIn("Option name='COMPRESS_GEOM'", layer_create_lco)

    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(
            RuntimeError, r'OGR was built without libspatialite support'
        ),
    ):
      with self.driver.CreateVector(
          str(self.vsimem_dir / 'no_spl.db'), options=['SPATIALITE=YES']
      ) as _:
        pass

    # Without HAVE_SPATIALITE, GetSpatialiteVersionNumber() is 0 (< 2.4.0),
    # so FORMAT=SPATIALITE falls back to m_bSpatialite2D=True (2D only).
    spl2d_path = str(self.vsimem_dir / 'spl2d.sqlite')
    with self.driver.CreateVector(spl2d_path) as ds:
      with gdal.quiet_warnings():
        lyr = ds.CreateLayer(
            'ptz',
            geom_type=ogr.wkbPoint25D,
            options=['FORMAT=SPATIALITE'],
        )
      feat = ogr.Feature(lyr.GetLayerDefn())
      feat.SetGeometry(ogr.CreateGeometryFromWkt('POINT Z (1 2 3)'))
      self.assertEqual(lyr.CreateFeature(feat), ogr.OGRERR_NONE)
      del feat
    with self._reopen(spl2d_path) as ds:
      feat = ds.GetLayer(0).GetNextFeature()
      self.assertIsNotNone(feat)
      got = feat.GetGeometryRef()
      self.assertIsNotNone(got)
      self.assertEqual(got.ExportToIsoWkt(), 'POINT (1 2)')

  def test_virtualshape_and_setsrid_disabled_pinned(self) -> None:
    # Pin VirtualShape and SetSRID behavior without HAVE_SPATIALITE
    # (ogr_spatialite_3, 7, and test_ogr_sql_ST_Area_on_ellipsoid).
    poly_shp = ogr_util.GetTestFilePath(_POLY_SHP_PATH)
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(
            RuntimeError, r'OGR was built without libspatialite support'
        ),
    ):
      with gdal.OpenEx(f'VirtualShape:{poly_shp}', gdal.OF_VECTOR) as _:
        pass

    with self.driver.CreateVector(':memory:') as ds:
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'no such function: SetSRID'),
      ):
        ds.ExecuteSQL('SELECT SetSRID(ST_MakePoint(1, 2), 4326)')

  def test_regexp_disabled_pinned(self) -> None:
    # Pin HAVE_PCRE / HAVE_PCRE2 disabled behavior (ogr_sqlite_34).
    with self.driver.CreateVector(':memory:') as ds:
      with (
          gdal.quiet_errors(),
          self.assertRaisesRegex(RuntimeError, r'no such function: REGEXP'),
      ):
        ds.ExecuteSQL("SELECT 'a' REGEXP 'a'")

  def test_vsicurl_disabled_pinned(self) -> None:
    # Pin HAVE_CURL disabled behavior in Google3 BUILD (ogr_sqlite_25).
    self.assertNotIn('/vsicurl/', gdal.GetFileSystemsPrefixes())
    with (
        gdal.quiet_errors(),
        self.assertRaisesRegex(RuntimeError, r'No such file or directory'),
    ):
      with gdal.OpenEx(
          '/vsicurl/http://example.invalid/polygon.db',
          gdal.OF_VECTOR,
      ) as _:
        pass


if __name__ == '__main__':
  googletest.main()
