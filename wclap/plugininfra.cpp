// What Two Filters uses of sst-plugininfra's platform code, for WebAssembly. The Linux versions use
// dladdr, backtrace and $HOME, which don't exist there.

#include "frames.h"

#include "sst/plugininfra/cpufeatures.h"
#include "sst/plugininfra/misc_platform.h"
#include "sst/plugininfra/paths.h"
#include "sst/plugininfra/version_information.h"

namespace sst::plugininfra
{
namespace paths
{
fs::path bestDocumentsVendorFolderPathFor(const std::string &, const std::string &)
{
    return fs::path{baconpaul::twofilters::web::getUserFolder().getFullPathName().toStdString()};
}
} // namespace paths

namespace misc_platform
{
void allocateConsole() {}
} // namespace misc_platform

namespace cpufeatures
{
// WebAssembly has no flags for denormals
FPUStateGuard::FPUStateGuard() : priorS(0) {}
FPUStateGuard::~FPUStateGuard() = default;
} // namespace cpufeatures

// CMake generates these from git in the original
const char *VersionInformation::git_commit_hash{TWOFILTERS_COMMIT};
const char *VersionInformation::git_branch{"wclap"};
const char *VersionInformation::git_tag{"v" TWOFILTERS_VERSION};
const char *VersionInformation::git_implied_display_version{"v" TWOFILTERS_VERSION " (WCLAP)"};
const char *VersionInformation::project_version{TWOFILTERS_VERSION};
const char *VersionInformation::project_version_and_hash{TWOFILTERS_VERSION};
const char *VersionInformation::cmake_source_dir{""};
const char *VersionInformation::cmake_compiler{TWOFILTERS_COMPILER};
const char *VersionInformation::build_date{__DATE__};
const char *VersionInformation::build_time{__TIME__};
const char *VersionInformation::build_host{"WebAssembly"};
} // namespace sst::plugininfra
