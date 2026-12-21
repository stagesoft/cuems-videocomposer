/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Helpers of the configuration tests: a private temporary directory, a scoped environment variable and captures of
// stdout/stderr.
#ifndef VIDEOCOMPOSER_UNIT_CONFIGTESTSUPPORT_H
#define VIDEOCOMPOSER_UNIT_CONFIGTESTSUPPORT_H

#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace videocomposer {
namespace unit {
namespace configtest {

inline void removeTree(const std::string& dir) {
    if (DIR* d = ::opendir(dir.c_str())) {
        while (dirent* e = ::readdir(d)) {
            const std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            const std::string path = dir + "/" + name;
            struct stat st;
            if (::lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) removeTree(path);
            else ::unlink(path.c_str());
        }
        ::closedir(d);
    }
    ::rmdir(dir.c_str());
}

// A directory of its own under /tmp, removed with its content on scope exit
class TempDir {
public:
    TempDir() {
        char tmpl[] = "/tmp/vc-unit-config-XXXXXX";
        if (const char* d = ::mkdtemp(tmpl)) dir_ = d;
    }
    ~TempDir() {
        if (!dir_.empty()) removeTree(dir_);
    }
    bool ok() const { return !dir_.empty(); }
    const std::string& dir() const { return dir_; }
    std::string path(const std::string& name) const { return dir_ + "/" + name; }
    // Writes the text byte for byte; returns the path (a path that does not exist if the write failed)
    std::string write(const std::string& name, const std::string& text) const {
        const std::string p = path(name);
        std::ofstream f(p, std::ios::binary);
        f << text;
        f.close();
        return f ? p : p + ".unwritten";
    }

private:
    std::string dir_;
};

inline std::string readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// Sets (or, with nullptr, unsets) an environment variable and puts the old state back
class ScopedEnv {
public:
    ScopedEnv(const char* name, const char* value) : name_(name) {
        const char* old = std::getenv(name);
        had_ = old != nullptr;
        if (had_) old_ = old;
        if (value) ::setenv(name, value, 1);
        else ::unsetenv(name);
    }
    ~ScopedEnv() {
        if (had_) ::setenv(name_.c_str(), old_.c_str(), 1);
        else ::unsetenv(name_.c_str());
    }

private:
    std::string name_, old_;
    bool had_ = false;
};

// What is written to std::cerr while this lives. Do not assert inside its scope: the message would be swallowed.
class CerrCapture {
public:
    CerrCapture() : old_(std::cerr.rdbuf(buf_.rdbuf())) {}
    ~CerrCapture() { std::cerr.rdbuf(old_); }
    std::string text() const { return buf_.str(); }

private:
    std::ostringstream buf_;
    std::streambuf* old_;
};

// What fn() writes to file descriptor 1 (printf and std::cout alike)
template <typename Fn>
std::string captureStdout(Fn fn) {
    std::cout.flush();
    std::fflush(stdout);
    std::FILE* sink = std::tmpfile();
    if (!sink) return std::string();
    const int saved = ::dup(1);
    ::dup2(::fileno(sink), 1);
    fn();
    std::cout.flush();
    std::fflush(stdout);
    ::dup2(saved, 1);
    ::close(saved);
    std::string out;
    std::rewind(sink);
    char buf[512];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), sink)) > 0) out.append(buf, n);
    std::fclose(sink);
    return out;
}

inline bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

}  // namespace configtest
}  // namespace unit
}  // namespace videocomposer

#endif  // VIDEOCOMPOSER_UNIT_CONFIGTESTSUPPORT_H
