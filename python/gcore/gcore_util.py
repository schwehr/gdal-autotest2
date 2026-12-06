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

"""Support for tests in gcore.

This supplements the helper code in gdrivers/gdrivers_util.py.
"""

from collections.abc import Generator
import contextlib
import errno
import os
import shutil
import tempfile

from absl import flags
from osgeo import gdal

FLAGS = flags.FLAGS


def GetTestFilePath(filename):
  return os.path.join(
      FLAGS.test_srcdir,
      'google3/third_party/gdal/autotest2/python/gcore/testdata',
      filename,
  )


@contextlib.contextmanager
def TestTemporaryDirectory(keep=False, prefix=None):
  tempdir_base = gdal.GetConfigOption('TMPDIR', tempfile.gettempdir())
  prefix = prefix or 'GdalAutotest2'
  tempdir = tempfile.mkdtemp(prefix + '-', dir=tempdir_base)
  try:
    yield tempdir
  finally:
    if not keep:
      shutil.rmtree(tempdir)


@contextlib.contextmanager
def GdalUnlinkWhenDone(filepath: str) -> Generator[None, None, None]:
  try:
    yield
  finally:
    gdal.Unlink(filepath)


@contextlib.contextmanager
def VsimemCleanupDir(dirpath: str) -> Generator[str, None, None]:
  try:
    yield dirpath
  finally:
    gdal.RmdirRecursive(dirpath)


def vsi_read_file_as_bytes(filepath: str, max_size: int) -> bytes:
  """Return the contents of a VSI file as raw bytes.

  Args:
    filepath: Path to the VSI file to read.
    max_size: Maximum number of bytes to read.

  Raises:
    IOError: If the file cannot be opened.
  """
  fh = gdal.VSIFOpenL(filepath, 'rb')
  if fh is None:
    raise IOError(f'Could not open file {filepath!r}')
  try:
    return gdal.VSIFReadL(1, max_size, fh)
  finally:
    gdal.VSIFCloseL(fh)


def vsi_read_file_as_string(filepath: str, max_size: int) -> str:
  """Return the contents of a VSI file as a UTF-8 string.

  Args:
    filepath: Path to the VSI file to read.
    max_size: Maximum number of bytes to read.


  Raises:
    IOError: If the file cannot be opened.
  """
  return vsi_read_file_as_bytes(filepath, max_size).decode('utf-8')


def SetupTestEnv():
  """Test in a known environment.

  If GDAL_PAM_PROXY_DIR is not set, GDAL wants to write auxiliary files next
  to the original file.  That does not work in some testing environments.
  """
  gdal_tmpdir = os.path.join(FLAGS.test_tmpdir, 'gdal_tmp')
  gdal_pamdir = os.path.join(FLAGS.test_tmpdir, 'pam_tmp')

  for path in gdal_tmpdir, gdal_pamdir:
    try:
      os.mkdir(path)
    except OSError as exception:
      if exception.errno != errno.EEXIST:
        raise

  gdal.SetConfigOption('TMPDIR', gdal_tmpdir)
  gdal.SetConfigOption('CPL_TMPDIR', gdal_tmpdir)
  gdal.SetConfigOption('GDAL_PAM_PROXY_DIR', gdal_pamdir)
