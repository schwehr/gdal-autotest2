# Copyright 2019 Google Inc. All Rights Reserved.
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

"""Rewrite of osr_validate.py for google3.

https://github.com/OSGeo/gdal/blob/master/autotest/osr/osr_validate.py
"""

import unittest

from osgeo import ogr
from osgeo import osr

from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python import gdaltest


class OsrValidateTest(gdaltest.TestCase):

  def testNoRootPointer(self):
    # test_osr_validate_1()
    srs = osr.SpatialReference()
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.Validate())

  def testUnrecognizedRootNode(self):
    # test_osr_validate_2()
    srs = osr.SpatialReference()
    srs.ImportFromWkt('FOO[]')
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.Validate())

  def testCorrupt(self):
    # test_osr_validate_3()
    srs = osr.SpatialReference()

    # No DATUM child in GEOGCS
    srs.ImportFromWkt('COMPD_CS[]')
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.Validate())

    srs.ImportFromWkt('COMPD_CS["MYNAME",GEOGCS[]]')
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.Validate())

    # AUTHORITY has wrong number of children (1), not 2.
    srs.ImportFromWkt('COMPD_CS["MYNAME",AUTHORITY[]]')
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.Validate())

    # Unexpected child for COMPD_CS `FOO'
    srs.ImportFromWkt('COMPD_CS["MYNAME",FOO[]]')
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.Validate())

  # TODO(schwehr): test_osr_validate_4()
  # TODO(schwehr): test_osr_validate_5()
  # TODO(schwehr): test_osr_validate_6()

  def testSetFromUserInput(self):
    # Extra not included in upstream.
    srs = osr.SpatialReference()
    self.assertEqual(ogr.OGRERR_CORRUPT_DATA, srs.SetFromUserInput('garbage'))

  def testAlbersConicalEqualArea(self):
    # Documents some behavior seen when investigating b/143178825
    wkt = '''
    PROJCS["Albers_Conical_Equal_Area",
        GEOGCS["NAD83",
          DATUM["North_American_Datum_1983",
            SPHEROID["GRS 1980", 6378137.0, 298.2572221010042,
              AUTHORITY["EPSG","7019"]],
            AUTHORITY["EPSG","6269"]],
          PRIMEM["Greenwich", 0.0],
          UNIT["degree", 0.017453292519943295],
          AXIS["Longitude", EAST],
          AXIS["Latitude", NORTH],
          AUTHORITY["EPSG","4269"]],
        PROJECTION["Albers_Conic_Equal_Area"],
        PARAMETER["central_meridian", -96.0],
        PARAMETER["latitude_of_origin", 23.0],
        PARAMETER["standard_parallel_1", 29.5],
        PARAMETER["false_easting", 0.0],
        PARAMETER["false_northing", 0.0],
        PARAMETER["standard_parallel_2", 45.5],
        UNIT["m", 1.0],
        AXIS["x", EAST],
        AXIS["y", NORTH]]'''
    srs = osr.SpatialReference()
    self.assertEqual(ogr.OGRERR_NONE, srs.ImportFromWkt(wkt))
    self.assertEqual(srs.Validate(), ogr.OGRERR_UNSUPPORTED_SRS)

    pretty = srs.ExportToPrettyWkt()
    # See description of cl/485715209 for why "central_meridian" and
    # "latitude_of_origin" are re-written as "longitude_of_center" and
    # "latitude_of_center" (respectively).
    self.assertIn('"longitude_of_center"', pretty)
    self.assertIn('"latitude_of_center"', pretty)


if __name__ == '__main__':
  googletest.main()
