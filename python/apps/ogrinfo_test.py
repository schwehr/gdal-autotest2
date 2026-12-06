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
# Copyright (c) 2010-2013, Even Rouault <even dot rouault at spatialys.com>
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

"""Tests the ogrinfo command line application.

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/pyscripts/test_ogrinfo_py.py
"""

import os
import re
import subprocess
import tempfile
import unittest

from google3.pyglib import resources
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util



class OgrinfoTest(unittest.TestCase):

  def setUp(self):
    self.ogrinfo = os.path.join(
        resources.GetARootDirWithAllResources(),
        'google3/third_party/gdal/ogrinfo',
    )
    super().setUp()

  def testGeojsonFromStdin(self):
    # Replaces the need for geojson_test.py test #12.
    cmd = [
        self.ogrinfo,
        '-ro',
        '-al',
        '{"type": "Point","coordinates": [100.0, 0.0]}',
    ]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('GeoJSON', result)
    self.assertIn('Geometry: Point', result)
    self.assertIn('Feature Count: 1', result)
    self.assertIn('WGS 84', result)
    self.assertIn('4326', result)
    self.assertIn('POINT (100 0)', result)

  def testPolygonFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_1."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('ESRI Shapefile', result)
    self.assertIn('poly (Polygon)', result)

  def testReadOnlyPolygonFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_2."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, '-ro', inputpath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('ESRI Shapefile', result)
    self.assertIn('poly (Polygon)', result)

  def testListAllLayersFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_3."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, '-al', inputpath]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 10', result)

  def testSingleLayerFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_4."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, 'poly']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 10', result)

  def testSelectStatementOnLayerFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_5."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, '-sql', 'select * from poly']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 10', result)

  def testWithoutFeatureGeometryOnLayerFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_6."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, 'poly', '-geom=no']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 10', result)
    self.assertNotIn('POLYGON', result)

  def testSummaryFeatureGeometryOnLayerFromShpFile(self):
    """This represents upstream test number: test_ogrinfo_py_7."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, 'poly', '-geom=summary']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 10', result)
    self.assertIn('POLYGON :', result)
    self.assertNotIn('POLYGON (', result)

  def testFeatureGeometryOnLayerFromShpFileBoundedSpatially(self):
    """This represents upstream test number: test_ogrinfo_py_8."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [
        self.ogrinfo,
        inputpath,
        'poly',
        '-spat',
        '479609',
        '4764629',
        '479764',
        '4764817',
    ]
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 4', result)

  def testFeatureGeometryOnLayerFromShpFileWhereQueryMatches(self):
    """This represents upstream test number: test_ogrinfo_py_9."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, 'poly', '-where', 'EAS_ID=171']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('Feature Count: 1', result)

  def testFeatureGeometryOnLayerFromShpFileFIDMatches(self):
    """This represents upstream test number: test_ogrinfo_py_10."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, 'poly', '-fid', '9']
    result = subprocess.check_output(cmd).decode()
    self.assertIn('OGRFeature(poly):9', result)

  def testFeatureGeometryOnLayerFromShpFileWithoutFieldValues(self):
    """This represents upstream test number: test_ogrinfo_py_11."""

    inputpath = gcore_util.GetTestFilePath('poly.shp')

    cmd = [self.ogrinfo, inputpath, 'poly', '-fields=no']
    result = subprocess.check_output(cmd).decode()
    self.assertNotIn('AREA (Real', result)
    self.assertIn('POLYGON (', result)

  def testRFC41Support(self):
    """This represents upstream test number: test_ogrinfo_py_22."""

    with tempfile.TemporaryDirectory() as tmp_dir:
      outputpath = os.path.join(tmp_dir, 'test_ogrinfo_22.csv')

      with open(outputpath, 'w') as f:
        f.write('_WKTgeom1_EPSG_4326,_WKTgeom2_EPSG_32631\n')
        f.write('"POINT(1 2)","POINT(3 4)"\n')

      cmd = [self.ogrinfo, outputpath]
      result = subprocess.check_output(cmd).decode()
      self.assertIn('1: test_ogrinfo_22 (Unknown (any), Unknown (any))', result)

      cmd = [self.ogrinfo, '-al', outputpath]
      result = subprocess.check_output(cmd).decode()
      self.assertMultiLineEqual(
          f"""INFO: Open of `{outputpath}'
      using driver `CSV' successful.

Layer name: test_ogrinfo_22
Geometry (geom__WKTgeom1_EPSG_4326): Unknown (any)
Geometry (geom__WKTgeom2_EPSG_32631): Unknown (any)
Feature Count: 1
Extent (geom__WKTgeom1_EPSG_4326): (1.000000, 2.000000) - (1.000000, 2.000000)
Extent (geom__WKTgeom2_EPSG_32631): (3.000000, 4.000000) - (3.000000, 4.000000)
SRS WKT (geom__WKTgeom1_EPSG_4326):
GEOGCRS["WGS 84",
    ENSEMBLE["World Geodetic System 1984 ensemble",
        MEMBER["World Geodetic System 1984 (Transit)"],
        MEMBER["World Geodetic System 1984 (G730)"],
        MEMBER["World Geodetic System 1984 (G873)"],
        MEMBER["World Geodetic System 1984 (G1150)"],
        MEMBER["World Geodetic System 1984 (G1674)"],
        MEMBER["World Geodetic System 1984 (G1762)"],
        MEMBER["World Geodetic System 1984 (G2139)"],
        MEMBER["World Geodetic System 1984 (G2296)"],
        ELLIPSOID["WGS 84",6378137,298.257223563,
            LENGTHUNIT["metre",1]],
        ENSEMBLEACCURACY[2.0]],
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
        SCOPE["Horizontal component of 3D system."],
        AREA["World."],
        BBOX[-90,-180,90,180]],
    ID["EPSG",4326]]
Data axis to CRS axis mapping: 2,1
SRS WKT (geom__WKTgeom2_EPSG_32631):
PROJCRS["WGS 84 / UTM zone 31N",
    BASEGEOGCRS["WGS 84",
        ENSEMBLE["World Geodetic System 1984 ensemble",
            MEMBER["World Geodetic System 1984 (Transit)"],
            MEMBER["World Geodetic System 1984 (G730)"],
            MEMBER["World Geodetic System 1984 (G873)"],
            MEMBER["World Geodetic System 1984 (G1150)"],
            MEMBER["World Geodetic System 1984 (G1674)"],
            MEMBER["World Geodetic System 1984 (G1762)"],
            MEMBER["World Geodetic System 1984 (G2139)"],
            MEMBER["World Geodetic System 1984 (G2296)"],
            ELLIPSOID["WGS 84",6378137,298.257223563,
                LENGTHUNIT["metre",1]],
            ENSEMBLEACCURACY[2.0]],
        PRIMEM["Greenwich",0,
            ANGLEUNIT["degree",0.0174532925199433]],
        ID["EPSG",4326]],
    CONVERSION["UTM zone 31N",
        METHOD["Transverse Mercator",
            ID["EPSG",9807]],
        PARAMETER["Latitude of natural origin",0,
            ANGLEUNIT["degree",0.0174532925199433],
            ID["EPSG",8801]],
        PARAMETER["Longitude of natural origin",3,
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
        SCOPE["Navigation and medium accuracy spatial referencing."],
        AREA["Between 0°E and 6°E, northern hemisphere between equator and 84°N, onshore and offshore. Algeria. Andorra. Belgium. Benin. Burkina Faso. Denmark - North Sea. France. Germany - North Sea. Ghana. Luxembourg. Mali. Netherlands. Niger. Nigeria. Norway. Spain. Togo. United Kingdom (UK) - North Sea."],
        BBOX[0,0,84,6]],
    ID["EPSG",32631]]
Data axis to CRS axis mapping: 1,2
Geometry Column 1 = geom__WKTgeom1_EPSG_4326
Geometry Column 2 = geom__WKTgeom2_EPSG_32631
_WKTgeom1_EPSG_4326: String (0.0)
_WKTgeom2_EPSG_32631: String (0.0)
OGRFeature(test_ogrinfo_22):1
  _WKTgeom1_EPSG_4326 (String) = POINT(1 2)
  _WKTgeom2_EPSG_32631 (String) = POINT(3 4)
  geom__WKTgeom1_EPSG_4326 = POINT (1 2)
  geom__WKTgeom2_EPSG_32631 = POINT (3 4)

""",
          result,
      )

  def testRFC41SupportWithGeomField(self):
    """This represents upstream test number: test_ogrinfo_py_23."""

    with tempfile.TemporaryDirectory() as tmp_dir:
      outputpath = os.path.join(tmp_dir, 'test_ogrinfo_23.csv')

      with open(outputpath, 'w') as f:
        f.write('_WKTgeom1_EPSG_4326,_WKTgeom2_EPSG_32631\n')
        f.write('"POINT(1 2)","POINT(3 4)"\n')
        f.write('"POINT(3 4)","POINT(1 2)"\n')

      cmd = [
          self.ogrinfo,
          '-al',
          outputpath,
          '-spat',
          '1',
          '2',
          '1',
          '2',
          '-geomfield',
          'geom__WKTgeom2_EPSG_32631',
      ]
      result = subprocess.check_output(cmd).decode()
      self.assertMultiLineEqual(
          f"""INFO: Open of `{outputpath}'
      using driver `CSV' successful.

Layer name: test_ogrinfo_23
Geometry (geom__WKTgeom1_EPSG_4326): Unknown (any)
Geometry (geom__WKTgeom2_EPSG_32631): Unknown (any)
Feature Count: 1
Extent (geom__WKTgeom1_EPSG_4326): (3.000000, 4.000000) - (3.000000, 4.000000)
Extent (geom__WKTgeom2_EPSG_32631): (1.000000, 2.000000) - (1.000000, 2.000000)
SRS WKT (geom__WKTgeom1_EPSG_4326):
GEOGCRS["WGS 84",
    ENSEMBLE["World Geodetic System 1984 ensemble",
        MEMBER["World Geodetic System 1984 (Transit)"],
        MEMBER["World Geodetic System 1984 (G730)"],
        MEMBER["World Geodetic System 1984 (G873)"],
        MEMBER["World Geodetic System 1984 (G1150)"],
        MEMBER["World Geodetic System 1984 (G1674)"],
        MEMBER["World Geodetic System 1984 (G1762)"],
        MEMBER["World Geodetic System 1984 (G2139)"],
        MEMBER["World Geodetic System 1984 (G2296)"],
        ELLIPSOID["WGS 84",6378137,298.257223563,
            LENGTHUNIT["metre",1]],
        ENSEMBLEACCURACY[2.0]],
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
        SCOPE["Horizontal component of 3D system."],
        AREA["World."],
        BBOX[-90,-180,90,180]],
    ID["EPSG",4326]]
Data axis to CRS axis mapping: 2,1
SRS WKT (geom__WKTgeom2_EPSG_32631):
PROJCRS["WGS 84 / UTM zone 31N",
    BASEGEOGCRS["WGS 84",
        ENSEMBLE["World Geodetic System 1984 ensemble",
            MEMBER["World Geodetic System 1984 (Transit)"],
            MEMBER["World Geodetic System 1984 (G730)"],
            MEMBER["World Geodetic System 1984 (G873)"],
            MEMBER["World Geodetic System 1984 (G1150)"],
            MEMBER["World Geodetic System 1984 (G1674)"],
            MEMBER["World Geodetic System 1984 (G1762)"],
            MEMBER["World Geodetic System 1984 (G2139)"],
            MEMBER["World Geodetic System 1984 (G2296)"],
            ELLIPSOID["WGS 84",6378137,298.257223563,
                LENGTHUNIT["metre",1]],
            ENSEMBLEACCURACY[2.0]],
        PRIMEM["Greenwich",0,
            ANGLEUNIT["degree",0.0174532925199433]],
        ID["EPSG",4326]],
    CONVERSION["UTM zone 31N",
        METHOD["Transverse Mercator",
            ID["EPSG",9807]],
        PARAMETER["Latitude of natural origin",0,
            ANGLEUNIT["degree",0.0174532925199433],
            ID["EPSG",8801]],
        PARAMETER["Longitude of natural origin",3,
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
        SCOPE["Navigation and medium accuracy spatial referencing."],
        AREA["Between 0°E and 6°E, northern hemisphere between equator and 84°N, onshore and offshore. Algeria. Andorra. Belgium. Benin. Burkina Faso. Denmark - North Sea. France. Germany - North Sea. Ghana. Luxembourg. Mali. Netherlands. Niger. Nigeria. Norway. Spain. Togo. United Kingdom (UK) - North Sea."],
        BBOX[0,0,84,6]],
    ID["EPSG",32631]]
Data axis to CRS axis mapping: 1,2
Geometry Column 1 = geom__WKTgeom1_EPSG_4326
Geometry Column 2 = geom__WKTgeom2_EPSG_32631
_WKTgeom1_EPSG_4326: String (0.0)
_WKTgeom2_EPSG_32631: String (0.0)
OGRFeature(test_ogrinfo_23):2
  _WKTgeom1_EPSG_4326 (String) = POINT(3 4)
  _WKTgeom2_EPSG_32631 (String) = POINT(1 2)
  geom__WKTgeom1_EPSG_4326 = POINT (3 4)
  geom__WKTgeom2_EPSG_32631 = POINT (1 2)

""",
          result,
      )


if __name__ == '__main__':
  unittest.main()
