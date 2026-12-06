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
# Copyright (c) 2010-2013, Even Rouault <even dot rouault at spatialys.com>
# Copyright (c) 2008, Frank Warmerdam <warmerdam@pobox.com>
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

"""Tests the gdal_rasterize command line application.

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/utilities/test_gdal_rasterize.py
"""

import os
import subprocess

from absl import flags
from osgeo import gdal
from osgeo import ogr
from osgeo import osr

from google3.pyglib import resources
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util
from google3.third_party.gdal.autotest2.python.ogr import ogr_util

FLAGS = flags.FLAGS


class GdalRasterizeTest(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    self._ext = ".tif"
    self.binary = os.path.join(
        resources.GetARootDirWithAllResources(),
        "google3/third_party/gdal/gdal_rasterize",
    )
    self.testdata = os.path.join(
        FLAGS.test_srcdir,
        "google3/third_party/gdal/autotest2/python/apps/testdata",
    )

    super().setUp(gdrivers_util.GTIFF_DRIVER, self._ext)

  def testRasterizeShapefile(self):
    tmp_dir = self.create_tempdir().full_path
    outputpath = os.path.join(tmp_dir, "out.tif")
    inputpath = gcore_util.GetTestFilePath("poly.shp")
    binary = os.path.join(
        resources.GetARootDirWithAllResources(),
        "google3/third_party/gdal/gdal_rasterize",
    )
    cmd = [
        binary,
        "-burn",
        "1",
        "-of",
        "gtiff",
        "-tr",
        "1000",
        "1000",
        inputpath,
        outputpath,
    ]
    subprocess.check_call(cmd)

    # Checks some information about the output.
    self.CheckOpen(outputpath)
    self.CheckGeoTransform((477815.53125, 1000.0, 0.0, 4766110.5, 0.0, -1000.0))
    self.CheckBand(1, 3, gdal_type=gdal.GDT_Float64)

  @googletest.skip('Currently fails msan.')
  @ogr_util.SkipIfDriverMissing(ogr_util.MAPINFO_DRIVER)
  def testSimplePolygonRasterization(self):
    """This represents upstream test number: test_gdal_rasterize_1."""
    tmp_dir = self.create_tempdir().full_path
    output_tif = os.path.join(tmp_dir, "rast1.tif")
    input_tab = os.path.join(tmp_dir, "rast1.tab")

    sr = osr.SpatialReference()
    sr.ImportFromEPSG(32631)
    sr_wkt = sr.ExportToWkt()
    target_ds = gdal.GetDriverByName("GTiff").Create(
        output_tif, 100, 100, 3, gdal.GDT_Byte
    )
    target_ds.SetGeoTransform((1000, 1, 0, 1100, 0, -1))
    target_ds.SetProjection(sr_wkt)
    target_ds = None  # pylint: disable=unused-variable
    rast_ogr_ds = ogr.GetDriverByName("MapInfo File").CreateDataSource(
        input_tab
    )
    rast_lyr = rast_ogr_ds.CreateLayer("rast1", srs=sr)
    rast_lyr.GetLayerDefn()
    field_defn = ogr.FieldDefn("foo")
    rast_lyr.CreateField(field_defn)
    wkt_geom = "POLYGON((1020 1030,1020 1045,1050 1045,1050 1030,1020 1030))"
    feat = ogr.Feature(rast_lyr.GetLayerDefn())
    feat.SetGeometryDirectly(ogr.Geometry(wkt=wkt_geom))
    rast_lyr.CreateFeature(feat)
    feat = ogr.Feature(rast_lyr.GetLayerDefn())
    rast_lyr.CreateFeature(feat)
    wkt_geom = "LINESTRING(1000 1000, 1100 1050)"
    feat = ogr.Feature(rast_lyr.GetLayerDefn())
    feat.SetGeometryDirectly(ogr.Geometry(wkt=wkt_geom))
    rast_lyr.CreateFeature(feat)
    rast_ogr_ds.Destroy()  # Should this be Close()?

    cmd = [
        self.binary,
        "-b",
        "3",
        "-b",
        "2",
        "-b",
        "1",
        "-burn",
        "200",
        "-burn",
        "220",
        "-burn",
        "240",
        "-l",
        "rast1",
        input_tab,
        output_tif,
    ]
    subprocess.check_call(cmd)
    target_ds = gdal.Open(output_tif)
    checksum = target_ds.GetRasterBand(2).Checksum()
    target_ds = None  # pylint: disable=unused-variable

    self.assertEqual(checksum, 6452)

  def testWithAllTouched(self):
    """This represents upstream test number: test_gdal_rasterize_2."""
    tmp_dir = self.create_tempdir().full_path
    output_tif = os.path.join(tmp_dir, "rast2.tif")
    target_ds = gdal.GetDriverByName("GTiff").Create(
        output_tif, 12, 12, 3, gdal.GDT_Byte
    )
    target_ds.SetGeoTransform((0, 1, 0, 12, 0, -1))
    target_ds = None  # pylint: disable=unused-variable

    cmd = [
        self.binary,
        "-at",
        "-b",
        "3",
        "-b",
        "2",
        "-b",
        "1",
        "-burn",
        "200",
        "-burn",
        "220",
        "-burn",
        "240",
        "-l",
        "cutline",
        os.path.join(self.testdata, "cutline.csv"),
        output_tif,
    ]
    subprocess.check_call(cmd)

    target_ds = gdal.Open(output_tif)
    checksum = target_ds.GetRasterBand(2).Checksum()
    target_ds = None  # pylint: disable=unused-variable

    self.assertEqual(checksum, 121)

  def testOTFReprojectionOfInputData(self):
    """This represents upstream test number: test_gdal_rasterize_6."""
    tmp_dir = self.create_tempdir().full_path
    input_csv = os.path.join(tmp_dir, "test_gdal_rasterize_6.csv")
    input_prj = os.path.join(tmp_dir, "test_gdal_rasterize_6.prj")
    output_tif = os.path.join(tmp_dir, "test_gdal_rasterize_6.tif")

    f = open(input_csv, "wb")
    f.write(b"""WKT,Value
"POLYGON((2 49,2 50,3 50,3 49,2 49))",255
""")
    f.close()
    f = open(input_prj, "wb")
    f.write(b"EPSG:4326")
    f.close()
    ds = gdal.GetDriverByName("GTiff").Create(output_tif, 100, 100)
    ds.SetGeoTransform([
        200000,
        (400000 - 200000) / 100,
        0,
        6500000,
        0,
        -(6500000 - 6200000) / 100,
    ])
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(3857)
    ds.SetProjection(sr.ExportToWkt())
    ds = None  # pylint: disable=unused-variable

    cmd = [
        self.binary,
        "-l",
        "test_gdal_rasterize_6",
        input_csv,
        output_tif,
        "-a",
        "Value",
    ]
    subprocess.check_call(cmd)

    ds = gdal.Open(output_tif)
    self.assertEqual(ds.GetRasterBand(1).Checksum(), 39190)
    ds = None  # pylint: disable=unused-variable

  def testSQliteDialect(self):
    """This represents upstream test number: test_gdal_rasterize_7."""
    tmp_dir = self.create_tempdir().full_path
    input_csv = os.path.join(tmp_dir, "test_gdal_rasterize_7.csv")
    output_tif = os.path.join(tmp_dir, "test_gdal_rasterize_7.tif")

    # Assume Spatialite is present.
    with open(input_csv, "wb") as f:
      x = (0, 0, 50, 50, 25)
      y = (0, 50, 0, 50, 25)
      f.write(b"WKT,Value\n")
      for i, xi in enumerate(x):
        r = "POINT(%d %d),1\n" % (xi, y[i])
        f.write(r.encode("ascii"))

    cmd = [
        self.binary,
        input_csv,
        output_tif,
        "-init",
        "0",
        "-burn",
        "1",
        "-sql",
        "SELECT ST_Buffer(GEOMETRY, 2) FROM test_gdal_rasterize_7",
        "-dialect",
        "sqlite",
        "-tr",
        "1",
        "1",
        "-te",
        "-1",
        "-1",
        "51",
        "51",
    ]
    subprocess.check_call(cmd)

    ds = gdal.Open(output_tif)
    data = ds.GetRasterBand(1).ReadAsArray()
    self.assertGreater(data.sum(), 5)

    ds = None  # pylint: disable=unused-variable

  def testOutputEncompassesAllInputPOintsOnAPointLayer(self):
    tmp_dir = self.create_tempdir().full_path
    input_csv = os.path.join(tmp_dir, "test_gdal_rasterize_8.csv")
    output_tif = os.path.join(tmp_dir, "test_gdal_rasterize_8.tif")

    f = open(input_csv, "wb")
    f.write(b"WKT,Value\n")
    f.write(b'"LINESTRING (0 0, 5 5, 10 0, 10 10)",1')
    f.close()

    cmd = [
        self.binary,
        input_csv,
        output_tif,
        "-init",
        "0",
        "-burn",
        "1",
        "-tr",
        "1",
        "1",
    ]
    subprocess.check_call(cmd)

    ds = gdal.Open(output_tif)
    cs = ds.GetRasterBand(1).Checksum()
    self.assertEqual(cs, 21)

    ds = None  # pylint: disable=unused-variable


if __name__ == "__main__":
  googletest.main()
