# Copyright 2017 Google Inc. All Rights Reserved.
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
# Copyright (c) 2005, Frank Warmerdam <warmerdam@pobox.com>
# Copyright (c) 2008-2011, Even Rouault <even dot rouault at mines-paris.org>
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

"""Tests for the EHDR (ESRI .hdr labelled/ESRI BIL) driver.

Format is described here:

https://gdal.org/drivers/raster/ehdr.html

Rewrite of:

https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/ehdr.py
"""
import glob
import os

from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python.gdrivers import gdrivers_util

DRIVER = gdrivers_util.EHDR_DRIVER
EXT = '.bil'


class TestReadEhdr(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)

  def getTestFilePath(self, filename):
    return gdrivers_util.GetTestFilePath(os.path.join(DRIVER, filename))

  def testDriver(self):
    self.CheckDriver()

  def testInfo(self):
    globpath = gdrivers_util.GetTestFilePath(DRIVER) + '/*.json'
    for jsonfile in sorted(glob.glob(globpath)):
      filepath = os.path.splitext(jsonfile)[0]
      with self.subTest(input=os.path.basename(filepath)):
        self.CheckOpen(filepath)
        self.CheckInfo()

  # TODO: b/335317901 - test_ehdr_1
  # TODO: b/335317901 - test_ehdr_2
  # TODO: b/335317901 - test_ehdr_3
  # TODO: b/335317901 - test_ehdr_4
  # TODO: b/335317901 - test_ehdr_6
  # TODO: b/335317901 - test_ehdr_7
  # TODO: b/335317901 - test_ehdr_8
  # TODO: b/335317901 - test_ehdr_9
  # TODO: b/335317901 - test_ehdr_10
  # TODO: b/335317901 - test_ehdr_11
  # TODO: b/335317901 - test_ehdr_12
  # TODO: b/335317901 - test_ehdr_13
  # TODO: b/335317901 - test_ehdr_14
  # TODO: b/335317901 - test_ehdr_rat
  # TODO: b/335317901 - test_ehdr_approx_stats_flag


class TestCreateCopyEhdr(gdrivers_util.DriverTestCase):

  def setUp(self):  # pyrefly: ignore[bad-override]
    super().setUp(DRIVER, EXT)

  def testCreateCopy(self):
    self.CheckCreateCopySimple(gdrivers_util.TIFF_BYTE_FILE)


# TODO(schwehr): Rewrite all the remaining tests.


if __name__ == '__main__':
  googletest.main()
