#include "newpipe/updater.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

using namespace newpipe::update;
int main() {
    assert(safe_path("sdmc:/switch/switch_newpipe.nro"));
    assert(safe_path("sdmc:/switch/NewPipe/switch_newpipe.nro"));
    assert(!safe_path("sdmc:/switch/../switch_newpipe.nro"));
    assert(!safe_path("sdmc:/switch/other.nro"));
    assert(!safe_path("nxlink:/switch_newpipe.nro"));
    assert(newer("v0.10.1", "0.9.5"));
    assert(newer("v0.2.0", "0.2.0-beta.9"));
    assert(newer("v0.2.0-beta.10", "0.2.0-beta.9"));
    assert(!newer("v0.1.0-beta.1", "0.1.0"));
    assert(!newer("v0.2.0/evil", "0.1.0"));
    assert(!newer("v0.1.0", "0.1.0"));

    const std::string hash = "23b7e07f8083e9e1c8fd5545a069017683ea93f8f0509ee46da5974c050726b1";
    const std::string assets = R"(,"assets":[{"name":"SHA256SUMS.txt"},{"name":"switch_newpipe.nro","size":220,"digest":"sha256:)" +
        hash + R"("}]})";
    auto json = R"([{"tag_name":"v0.2.0-beta.1","prerelease":true,"draft":false)" + assets +
        R"(,{"tag_name":"v0.1.0","prerelease":false,"draft":false)" + assets + "]";
    auto release = select_release(json, false);
    assert(release && release->tag == "v0.1.0");
    assert(select_release(json, true)->tag == "v0.2.0-beta.1");
    assert(!select_release("not json", true));

    char temp[] = "/tmp/switch-newpipe-test-XXXXXX";
    assert(mkdtemp(temp));
    const auto path = std::string(temp) + "/app.nro";
    const auto staged = path + ".download";
    const std::string sums = hash + "  switch_newpipe.nro\n";
    std::ofstream(path) << "old";
    assert(!replace(path));
    assert(std::filesystem::file_size(path) == 3);
    std::ofstream(staged, std::ios::binary) << std::string(16, 0) << "NRO0" << std::string(200, 0);
    assert(!verify(staged, *release, "bad  switch_newpipe.nro\n"));
    assert(verify(staged, *release, sums));
    assert(replace(path));
    assert(std::filesystem::file_size(path + ".bak") == 3);
    std::ofstream(path, std::ios::app) << 'x';
    assert(!verify(path, *release, sums));
    std::filesystem::remove_all(temp);
    std::cout << "Updater tests passed\n";
}
