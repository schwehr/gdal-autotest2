// Copyright 2026 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Tests for GDALTee algorithms (apps/gdalalg_tee.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/apps/gdalalg_tee.cpp

#include "third_party/gdal/apps/gdalalg_tee.h"

#include <memory>
#include <string>
#include <vector>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/apps/gdalalg_pipeline_step_stub.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_priv.h"

namespace autotest2 {
namespace {

class StubStepAlgorithm final : public GDALRasterPipelineStepAlgorithm {
 public:
  explicit StubStepAlgorithm(bool has_output_string)
      : GDALRasterPipelineStepAlgorithm("stub_step", "Stub step", ""),
        has_output_string_(has_output_string) {}

  bool HasOutputString() const override { return has_output_string_; }
  bool RunStep(GDALPipelineStepRunContext& /*ctxt*/) override { return true; }

 private:
  bool has_output_string_ = false;
};

class StubNestedPipelineAlgorithm final : public GDALAbstractPipelineAlgorithm {
 public:
  StubNestedPipelineAlgorithm()
      : GDALAbstractPipelineAlgorithm("stub_pipeline", "Stub pipeline", "") {}

  int GetInputType() const override { return GDAL_OF_RASTER; }
  int GetOutputType() const override { return GDAL_OF_RASTER; }
  bool HasSteps() const override { return has_steps_; }
  bool HasOutputString() const override { return has_output_string_; }

  std::unique_ptr<GDALPipelineStepAlgorithm> GetStepAlg(
      const std::string& name) const override {
    if (name == matching_step_name_) {
      return std::make_unique<StubStepAlgorithm>(step_has_output_string_);
    }
    return nullptr;
  }

  bool ParseCommandLineArguments(
      const std::vector<std::string>& /*args*/) override {
    return true;
  }

  bool RunStep(GDALPipelineStepRunContext& /*ctxt*/) override {
    SetOutputString(step_output_);
    return true;
  }

  void set_has_steps(bool has_steps) { has_steps_ = has_steps; }
  void set_has_output_string(bool has_output_string) {
    has_output_string_ = has_output_string;
  }
  void set_matching_step(const std::string& name, bool has_output_string) {
    matching_step_name_ = name;
    step_has_output_string_ = has_output_string;
  }
  void set_step_output(const std::string& step_output) {
    step_output_ = step_output;
  }

 private:
  bool has_steps_ = false;
  bool has_output_string_ = false;
  std::string matching_step_name_{};
  bool step_has_output_string_ = false;
  std::string step_output_{};
};

TEST(GdalalgTeeTest, ConstructAndDestroyRaster) {
  auto alg = std::make_unique<GDALTeeRasterAlgorithm>();
  ASSERT_NE(nullptr, alg);
  EXPECT_EQ("tee", alg->GetName());
  EXPECT_FALSE(alg->IsNativelyStreamingCompatible());
  EXPECT_TRUE(alg->CanBeMiddleStep());
  EXPECT_TRUE(alg->CanBeLastStep());
  EXPECT_TRUE(alg->GeneratesFilesFromUserInput());
  EXPECT_FALSE(alg->HasOutputString());
}

TEST(GdalalgTeeTest, ConstructAndDestroyVector) {
  auto alg = std::make_unique<GDALTeeVectorAlgorithm>();
  ASSERT_NE(nullptr, alg);
  EXPECT_EQ("tee", alg->GetName());
  EXPECT_FALSE(alg->IsNativelyStreamingCompatible());
  EXPECT_TRUE(alg->CanBeMiddleStep());
  EXPECT_TRUE(alg->CanBeLastStep());
  EXPECT_TRUE(alg->GeneratesFilesFromUserInput());
  EXPECT_FALSE(alg->HasOutputString());
}

TEST(GdalalgTeeTest, BindFilenameAndCopyFilenameBindingsFrom) {
  StubNestedPipelineAlgorithm nested_without_output;
  nested_without_output.set_has_steps(true);
  nested_without_output.set_has_output_string(false);

  StubNestedPipelineAlgorithm nested_with_output;
  nested_with_output.set_has_steps(true);
  nested_with_output.set_has_output_string(true);

  GDALTeeRasterAlgorithm source_alg;
  EXPECT_TRUE(source_alg.BindFilename("quiet_pipe", &nested_without_output,
                                      {"convert"}));
  EXPECT_FALSE(source_alg.HasOutputString());
  EXPECT_TRUE(
      source_alg.BindFilename("nested_pipe", &nested_with_output, {"info"}));
  EXPECT_FALSE(
      source_alg.BindFilename("nested_pipe", &nested_with_output, {"info"}));
  EXPECT_TRUE(source_alg.HasOutputString());

  GDALTeeRasterAlgorithm copied_alg;
  EXPECT_FALSE(copied_alg.HasOutputString());
  copied_alg.CopyFilenameBindingsFrom(&source_alg);
  EXPECT_TRUE(copied_alg.HasOutputString());
}

TEST(GdalalgTeeTest, HasOutputStringResolvesStepSuffixesBeforeStepsExist) {
  {
    StubNestedPipelineAlgorithm nested;
    nested.set_has_steps(false);
    nested.set_matching_step("info", /*has_output_string=*/true);
    GDALTeeRasterAlgorithm alg;
    ASSERT_TRUE(alg.BindFilename("p1", &nested, {"info"}));
    EXPECT_TRUE(alg.HasOutputString());
  }

  {
    StubNestedPipelineAlgorithm nested;
    nested.set_has_steps(false);
    nested.set_matching_step("info-raster", /*has_output_string=*/true);
    GDALTeeRasterAlgorithm alg;
    ASSERT_TRUE(alg.BindFilename("p1", &nested, {"info"}));
    EXPECT_TRUE(alg.HasOutputString());
  }

  {
    StubNestedPipelineAlgorithm nested;
    nested.set_has_steps(false);
    nested.set_matching_step("info-vector", /*has_output_string=*/true);
    GDALTeeVectorAlgorithm alg;
    ASSERT_TRUE(alg.BindFilename("p1", &nested, {"info"}));
    EXPECT_TRUE(alg.HasOutputString());
  }

  {
    StubNestedPipelineAlgorithm nested;
    nested.set_has_steps(false);
    nested.set_matching_step("info-vector", /*has_output_string=*/false);
    GDALTeeVectorAlgorithm alg;
    ASSERT_TRUE(
        alg.BindFilename("p1", &nested, {"--unrecognized-token", "info"}));
    EXPECT_FALSE(alg.HasOutputString());
  }
}

TEST(GdalalgTeeTest, RunStepForwardsCommandLineFlagAndAppendsOutputString) {
  GDALRegister_MEM();
  GDALDriver* drv = GetGDALDriverManager()->GetDriverByName("MEM");
  ASSERT_NE(nullptr, drv);
  std::unique_ptr<GDALDataset> src_ds(
      drv->Create("", 4, 4, 1, GDT_Byte, nullptr));
  ASSERT_NE(nullptr, src_ds);

  StubNestedPipelineAlgorithm nested;
  nested.set_step_output("nested_output_text");

  GDALTeeRasterAlgorithm alg;
  alg.GetInputDatasets().emplace_back(src_ds.get());
  ASSERT_TRUE(alg.BindFilename("nested_pipe", &nested, {"info"}));
  ASSERT_TRUE(alg.ParseCommandLineArguments({"nested_pipe"}));
  alg.SetCalledFromCommandLine();

  EXPECT_FALSE(nested.IsCalledFromCommandLine());
  EXPECT_TRUE(alg.Run());
  EXPECT_TRUE(nested.IsCalledFromCommandLine());
  EXPECT_EQ("nested_output_text", alg.GetOutputString());
  EXPECT_EQ(src_ds.get(), alg.GetOutputDataset().GetDatasetRef());
}

}  // namespace
}  // namespace autotest2

// TODO: b/335317901 - Cover remaining RunStep branches in apps/gdalalg_tee.h.
