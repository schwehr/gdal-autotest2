# Copyright 2025 Google Inc. All Rights Reserved.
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
# Copyright (c) 2008, Frank Warmerdam <warmerdam@pobox.com>
# Copyright (c) 2008-2013, Even Rouault <even dot rouault at spatialys.com>
#
# SPDX-License-Identifier: MIT
###############################################################################

"""Test simple Geotransform based transformer.

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/gcore/transformer.py
"""

from osgeo import gdal
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util

EXT = "NONE"
# Not really, but it works as a placeholder.
DRIVER = gdrivers_util.GTIFF_DRIVER


class TransformerTest(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(gdrivers_util.VRT_DRIVER, EXT)
    gdal.UseExceptions()

  # TODO: b/335317901 - test_transformer_1
  # TODO: b/335317901 - test_transformer_2
  # TODO: b/335317901 - test_transformer_3
  # TODO: b/335317901 - test_transformer_homography
  # TODO: b/335317901 - test_transformer_4

  def test_transformer_5(self):
    filepath = gcore_util.GetTestFilePath("rpc.vrt")
    ds = gdal.Open(filepath)

    # TODO: b/335317901 - flush out this section of tests.

    # Test HEIGHT_DEFAULT in RPC metadata domain
    tmp_ds = gdal.GetDriverByName(gdrivers_util.VRT_DRIVER).CreateCopy("", ds)
    tmp_ds.SetMetadataItem("HEIGHT_DEFAULT", "30", "RPC")
    tr = gdal.Transformer(tmp_ds, None, ["METHOD=RPC"])

    success, pnt = tr.TransformPoint(0, 20.5, 10.5)
    self.assertTrue(success)
    self.assertAlmostEqual(pnt[0], 125.64828521533849, places=6)
    self.assertAlmostEqual(pnt[1], 39.869345204440144, places=6)

    # TODO: b/335317901 - flush out this section of tests.

  # TODO: b/335317901 - test_transformer_6
  # TODO: b/335317901 - test_transformer_7
  # TODO: b/335317901 - test_transformer_8
  # TODO: b/335317901 - test_transformer_9
  # TODO: b/335317901 - test_transformer_10
  # TODO: b/335317901 - test_transformer_11
  # TODO: b/335317901 - test_transformer_12
  # TODO: b/335317901 - test_transformer_13
  # TODO: b/335317901 - test_transformer_14
  # TODO: b/335317901 - test_transformer_15
  # TODO: b/335317901 - test_transformer_16
  # TODO: b/335317901 - test_transformer_17
  # TODO: b/335317901 - test_transformer_longlat_wrap_outside_180
  # TODO: b/335317901 - test_transformer_no_reverse_method
  # TODO: b/335317901 - test_transformer_tps_precision
  # TODO: b/335317901 - test_transformer_image_no_srs
  # TODO: b/335317901 - test_transformer_dem_overrride_srs
  # TODO: b/335317901 - test_transformer_SuggestedWarpOutput_from_Transformer
  # TODO: b/335317901 - test_transformer_SuggestedWarpOutput_from_options
  # TODO: b/335317901 - test_transformer_gcp_antimeridian_unwrap


if __name__ == "__main__":
  googletest.main()
