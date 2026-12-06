"""google3 port of upstream autotest/gcore/tiff_srs.py

See https://github.com/OSGeo/gdal/blob/master/autotest/gcore/tiff_srs.py.
"""

from osgeo import gdal
from osgeo import osr
from google3.testing.pybase import googletest
from google3.third_party.gdal.autotest2.python import gdaltest
from google3.third_party.gdal.autotest2.python.gcore import gcore_util


class TiffSrsTest(gdaltest.TestCase):

  def test_tiff_srs_write_epsg3857(self):
    tmpfile = '/vsimem/tmp.tif'
    ds = gdal.GetDriverByName('GTiff').Create(tmpfile, 1, 1)
    sr = osr.SpatialReference()
    sr.ImportFromEPSG(3857)
    ds.SetSpatialRef(sr)
    ds = None
    ds = gdal.Open(tmpfile)
    self.assertEqual(sr.GetName(), 'WGS 84 / Pseudo-Mercator')
    self.assertEqual(sr.GetAuthorityCode(None), '3857')
    data = gcore_util.vsi_read_file_as_bytes(tmpfile, max_size=100000)
    gdal.Unlink(tmpfile)
    self.assertNotIn(b'ESRI PE String', data)


if __name__ == '__main__':
  googletest.main()
