#ifndef THIRD_PARTY_GDAL_AUTOTEST2_CPP_UTIL_VSIMEM_H_
#define THIRD_PARTY_GDAL_AUTOTEST2_CPP_UTIL_VSIMEM_H_

#include <string>
#include <string_view>

#include "base/logging.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {

// Creates a /vsimem/ directory and removes it recursively when the instance
// goes out of scope.
class ScopedVsiDir {
 public:
  explicit ScopedVsiDir(std::string_view dir) : dir_(NormalizeVsiDir(dir)) {
    CHECK_EQ(0, VSIMkdirRecursive(dir_.c_str(), 0755)) << dir_;
  }
  ScopedVsiDir(const ScopedVsiDir&) = delete;
  ScopedVsiDir& operator=(const ScopedVsiDir&) = delete;
  ScopedVsiDir(ScopedVsiDir&&) = delete;
  ScopedVsiDir& operator=(ScopedVsiDir&&) = delete;
  ~ScopedVsiDir() { VSIRmdirRecursive(dir_.c_str()); }

  const std::string& dir() const { return dir_; }

  std::string Path(std::string_view filename) const {
    std::string out;
    out.reserve(dir_.size() + 1 + filename.size());
    out.append(dir_);
    out.push_back('/');
    out.append(filename);
    return out;
  }

  std::string Subdir(std::string_view name) const {
    std::string sub = Path(name);
    CHECK_EQ(0, VSIMkdir(sub.c_str(), 0755)) << sub;
    return sub;
  }

 private:
  static std::string NormalizeVsiDir(std::string_view dir) {
    while (dir.ends_with('/')) {
      dir.remove_suffix(1);
    }
    constexpr std::string_view kPrefix = "/vsimem/";
    CHECK(dir.starts_with(kPrefix) && dir.size() > kPrefix.size())
        << "ScopedVsiDir requires a subdirectory under /vsimem/, got: " << dir;
    std::string_view rest = dir.substr(kPrefix.size());
    while (!rest.empty()) {
      const std::string_view::size_type slash = rest.find('/');
      const std::string_view segment = rest.substr(0, slash);
      CHECK(segment != "..")
          << "ScopedVsiDir path must not contain '..': " << dir;
      if (slash == std::string_view::npos) break;
      rest.remove_prefix(slash + 1);
    }
    return std::string(dir);
  }

  std::string dir_;
};

// Writes a buffer to an in-memory filesystem and deletes the file when the
// instance goes out of scope.
class VsiMemTempWrapper {
 public:
  VsiMemTempWrapper(const std::string &filename, const std::string &data)
      : filename_(filename) {
    VSILFILE *file = VSIFOpenL(filename.c_str(), "wb");
    CHECK_NE(nullptr, file);
    CHECK_EQ(1, VSIFWriteL(data.c_str(), data.length(), 1, file));
    CHECK_EQ(0, VSIFCloseL(file));
  }
  ~VsiMemTempWrapper() { CHECK_EQ(0, VSIUnlink(filename_.c_str())); }

 private:
  std::string filename_;
};

// Writes a buffer to an in-memory filesystem and deletes the file when the
// instance goes out of scope.
class VsiMemMaybeTempWrapper {
 public:
  VsiMemMaybeTempWrapper(const std::string &filename, const std::string &data,
                         bool do_it)
      : filename_(filename), do_it_(do_it) {
    if (!do_it_) return;
    VSILFILE *file = VSIFOpenL(filename.c_str(), "wb");
    CHECK_NE(nullptr, file);
    CHECK_EQ(1, VSIFWriteL(data.c_str(), data.length(), 1, file));
    CHECK_EQ(0, VSIFCloseL(file));
  }
  ~VsiMemMaybeTempWrapper() {
    if (!do_it_) return;
    CHECK_EQ(0, VSIUnlink(filename_.c_str()));
  }

 private:
  std::string filename_;
  bool do_it_;
};

}  // namespace autotest2

#endif  // THIRD_PARTY_GDAL_AUTOTEST2_CPP_UTIL_VSIMEM_H_
