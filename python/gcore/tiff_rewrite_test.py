# Copyright 2021 Google Inc. All Rights Reserved.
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
#
# A portion of this test (denoted below) consists of a rewrite of a test
# originally licensed as follows:
#
#
# GDAL/OGR General
# ----------------
#
# In general GDAL/OGR is licensed under an MIT/X style license with the
# following terms:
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
"""Tests for b/203107466."""

import array

from absl import flags
from osgeo import gdal
from google3.pyglib.contrib.gpathlib import gpath
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util

DRIVER = gdrivers_util.GTIFF_DRIVER

FLAGS = flags.FLAGS


class TiffRewriteTest(googletest.TestCase):

  def setUp(self):
    super().setUp()
    self.driver = gdal.GetDriverByName(DRIVER)
    self.tmpdir = gpath.GPath(FLAGS.test_tmpdir)

  def testRewriteTiff(self):
    """Repro case for upstream gdal issue https://github.com/OSGeo/gdal/issues/4538 (patched in libtiff).

    Relevant commit:
    https://gitlab.com/libtiff/libtiff/-/commit/be9e2ccc8f050ac75e0dbfcd7d21fd017915be56

    Test rewritten from:
    https://github.com/OSGeo/gdal/issues/4538#issuecomment-926031302
    """
    w = 144
    h = 128
    file = self.tmpdir / 'gdal-4538.tif'

    def gen_test_data(zeros_count):
      # pytype: disable=unsupported-operands
      return (b'\x00' * zeros_count +
              array.array('B', [i % 255 for i in range(w * h - zeros_count)]))
      # pytype: enable=unsupported-operands

    dataset = self.driver.Create(
        str(file),
        w * 2,
        h,
        1,
        options=[
            'COMPRESS=PACKBITS', 'TILED=YES', 'BLOCKXSIZE=' + str(w),
            'BLOCKYSIZE=' + str(h)
        ])
    # Magic number: this many zeros triggers a change in compressed tile size
    # which triggers GDAL issue #4538.  Most any other number will not.
    magic_zeros = w * h // 2 - 645
    band = dataset.GetRasterBand(1)
    band.WriteRaster(0, 0, w, h, gen_test_data(magic_zeros))
    band.WriteRaster(w, 0, w, h, gen_test_data(magic_zeros + 8))
    dataset = None
    dataset = gdal.Open(str(file), gdal.GA_Update)
    band = dataset.GetRasterBand(1)
    band.ReadRaster(w, 0, w, h)
    band.WriteRaster(0, 0, w, h, gen_test_data(0))
    dataset.FlushCache()
    self.assertEqual(band.ReadRaster(0, 0, w, h), gen_test_data(0))
    self.assertEqual(
        band.ReadRaster(w, 0, w, h), gen_test_data(magic_zeros + 8))

  def testRewriteSparseTile(self):
    """Google-provided repro case for upstream libtiff issue #309.

    See: https://gitlab.com/libtiff/libtiff/-/issues/309
    """
    file = self.tmpdir / 'libtiff-309.tif'
    w = 144
    h = 128
    dataset = self.driver.Create(
        str(file),
        w * 3,
        h,
        1,
        options=[
            'SPARSE_OK=YES', 'TILED=YES', 'BLOCKXSIZE=' + str(w),
            'BLOCKYSIZE=' + str(h)
        ])
    # pytype: disable=unsupported-operands
    data = b'' + array.array('B', [i % 255 for i in range(w * h)])
    # pytype: enable=unsupported-operands
    band = dataset.GetRasterBand(1)
    # Flush zero-byte tiles in stripes 0 and 2.
    band.WriteRaster(w * 1, 0, w, h, data)  # Stripe 1.
    dataset.FlushCache()
    # Trigger a rewrite-in-place of the 0-byte tile in stripe 2,
    # which is no longer sparse, so is appended to the end of the file,
    # involving a 0-byte "copy".
    band.WriteRaster(w * 0, 0, w, h, data)  # Stripe 0.
    band.WriteRaster(w * 1, 0, w, h, data)
    band.WriteRaster(w * 2, 0, w, h, data)  # Stripe 2.
    dataset.FlushCache()
    # Minimal test.
    self.assertEqual(band.ReadRaster(w * 2, 0, w, h), data)
    # Also check remaining contents for corruption.
    self.assertEqual(band.ReadRaster(w * 0, 0, w, h), data)
    self.assertEqual(band.ReadRaster(w * 1, 0, w, h), data)


if __name__ == '__main__':
  googletest.main()
