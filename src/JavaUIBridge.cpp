#include <android/log.h>
#include <dlfcn.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
constexpr const char* kTag = "JavaUIBridge";
constexpr const char* kPackFolder = "VDX-DesktopUI";
constexpr const char* kPackUuid = "da38509f-def0-4d53-a6a1-a1d903479560";
constexpr const char* kPackVersion = "[3,3,0]";

void logInfo(const char* format, ...) {
    va_list args;
    va_start(args, format);
    __android_log_vprint(ANDROID_LOG_INFO, kTag, format, args);
    va_end(args);
}

void logError(const char* format, ...) {
    va_list args;
    va_start(args, format);
    __android_log_vprint(ANDROID_LOG_ERROR, kTag, format, args);
    va_end(args);
}

std::string parentPath(const std::string& path) {
    const auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return path.substr(0, slash);
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '/') return a + b;
    return a + "/" + b;
}

bool isDirectory(const std::string& path) {
    struct stat st {};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool ensureDirectory(const std::string& path) {
    if (path.empty()) return false;
    std::string current;
    current.reserve(path.size());
    for (char c : path) {
        current.push_back(c);
        if (c == '/' && current.size() == 1) continue;
        if (c == '/') {
            if (mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) return false;
        }
    }
    if (mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) return false;
    return isDirectory(current);
}

bool copyFile(const std::string& source, const std::string& target) {
    FILE* in = std::fopen(source.c_str(), "rb");
    if (!in) return false;

    const std::string temp = target + ".jui-tmp";
    FILE* out = std::fopen(temp.c_str(), "wb");
    if (!out) {
        std::fclose(in);
        return false;
    }

    char buffer[64 * 1024];
    bool ok = true;
    for (;;) {
        const size_t readCount = std::fread(buffer, 1, sizeof(buffer), in);
        if (readCount && std::fwrite(buffer, 1, readCount, out) != readCount) {
            ok = false;
            break;
        }
        if (readCount < sizeof(buffer)) {
            if (std::ferror(in)) ok = false;
            break;
        }
    }
    if (std::fflush(out) != 0) ok = false;
    if (std::fclose(out) != 0) ok = false;
    std::fclose(in);

    if (ok) {
        if (rename(temp.c_str(), target.c_str()) != 0) ok = false;
    }
    if (!ok) unlink(temp.c_str());
    if (ok) chmod(target.c_str(), 0644);
    return ok;
}

bool copyDirectory(const std::string& source, const std::string& target) {
    DIR* dir = opendir(source.c_str());
    if (!dir) return false;
    if (!ensureDirectory(target)) {
        closedir(dir);
        return false;
    }

    bool ok = true;
    while (dirent* item = readdir(dir)) {
        if (!std::strcmp(item->d_name, ".") || !std::strcmp(item->d_name, "..")) continue;
        const std::string from = joinPath(source, item->d_name);
        const std::string to = joinPath(target, item->d_name);
        struct stat st {};
        if (lstat(from.c_str(), &st) != 0) {
            ok = false;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (!copyDirectory(from, to)) ok = false;
        } else if (S_ISREG(st.st_mode)) {
            if (!ensureDirectory(parentPath(to)) || !copyFile(from, to)) ok = false;
        }
    }
    closedir(dir);
    return ok;
}

bool removeDirectory(const std::string& path) {
    DIR* dir = opendir(path.c_str());
    if (!dir) return errno == ENOENT;
    bool ok = true;
    while (dirent* item = readdir(dir)) {
        if (!std::strcmp(item->d_name, ".") || !std::strcmp(item->d_name, "..")) continue;
        const std::string child = joinPath(path, item->d_name);
        struct stat st {};
        if (lstat(child.c_str(), &st) != 0) {
            ok = false;
        } else if (S_ISDIR(st.st_mode)) {
            if (!removeDirectory(child)) ok = false;
        } else if (unlink(child.c_str()) != 0) {
            ok = false;
        }
    }
    closedir(dir);
    if (rmdir(path.c_str()) != 0) ok = false;
    return ok;
}

std::string readText(const std::string& path) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return {};
    std::string result;
    char buffer[8192];
    for (;;) {
        const size_t count = std::fread(buffer, 1, sizeof(buffer), file);
        if (count) result.append(buffer, count);
        if (count < sizeof(buffer)) break;
    }
    std::fclose(file);
    return result;
}

bool writeTextAtomic(const std::string& path, const std::string& value) {
    if (!ensureDirectory(parentPath(path))) return false;
    const std::string temp = path + ".jui-tmp";
    FILE* file = std::fopen(temp.c_str(), "wb");
    if (!file) return false;
    const bool wrote = std::fwrite(value.data(), 1, value.size(), file) == value.size();
    const bool flushed = std::fflush(file) == 0;
    const bool closed = std::fclose(file) == 0;
    if (!wrote || !flushed || !closed || rename(temp.c_str(), path.c_str()) != 0) {
        unlink(temp.c_str());
        return false;
    }
    chmod(path.c_str(), 0644);
    return true;
}

bool packAlreadyInstalled(const std::string& destination) {
    const std::string manifest = readText(joinPath(destination, "manifest.json"));
    return manifest.find(kPackUuid) != std::string::npos &&
           manifest.find(kPackVersion) != std::string::npos;
}

bool activateGlobalPack(const std::string& gamesRoot) {
    const std::string path = joinPath(gamesRoot, "global_resource_packs.json");
    std::string content = readText(path);
    if (content.empty()) content = "[]";

    if (content.find(kPackUuid) != std::string::npos) return true;

    const size_t first = content.find('[');
    const size_t last = content.find_last_of(']');
    if (first == std::string::npos || last == std::string::npos || last < first) {
        logError("global_resource_packs.json is not a JSON array; leaving it unchanged");
        return false;
    }

    const std::string entry =
        std::string("{\"pack_id\":\"") + kPackUuid +
        "\",\"version\":" + kPackVersion + "}";

    size_t firstContent = first + 1;
    while (firstContent < last &&
           (content[firstContent] == ' ' || content[firstContent] == '\n' ||
            content[firstContent] == '\r' || content[firstContent] == '\t')) {
        ++firstContent;
    }
    const bool emptyArray = firstContent == last;

    // Put the UI pack first in the global stack so its menu textures take priority.
    const std::string insertion = emptyArray
        ? "\n  " + entry + "\n"
        : "\n  " + entry + ",";
    content.insert(first + 1, insertion);
    return writeTextAtomic(path, content);
}

void installResourcePack(const std::string& modDir) {
    const std::string source = joinPath(modDir, kPackFolder);
    const std::string manifest = joinPath(source, "manifest.json");
    if (access(manifest.c_str(), R_OK) != 0) {
        logError("Bundled UI pack not found at %s", source.c_str());
        return;
    }

    // A .levipack mod lives at .../Android/data/<game-package>/mods/<mod-name>.
    // Bedrock's external content root for that app is .../files/games/com.mojang.
    const std::string appDataRoot = parentPath(parentPath(modDir));
    const std::string gamesRoot = joinPath(appDataRoot, "files/games/com.mojang");
    const std::string resourceRoot = joinPath(gamesRoot, "resource_packs");
    const std::string destination = joinPath(resourceRoot, kPackFolder);

    if (packAlreadyInstalled(destination)) {
        logInfo("VDX resource pack is already installed");
    } else {
        if (isDirectory(destination) && !removeDirectory(destination)) {
            logError("Could not replace previous VDX pack at %s", destination.c_str());
            return;
        }
        if (!ensureDirectory(resourceRoot) || !copyDirectory(source, destination) ||
            access(joinPath(destination, "manifest.json").c_str(), R_OK) != 0) {
            logError("Could not install VDX resource pack to %s", destination.c_str());
            return;
        }
        logInfo("Installed bundled VDX resource pack to %s", destination.c_str());
    }

    if (activateGlobalPack(gamesRoot)) {
        logInfo("VDX resource pack is enabled globally");
    } else {
        logError("VDX pack copied but could not be enabled globally");
    }
}

void loadForceCloseOreUI(const std::string& modDir) {
    const std::string path = joinPath(modDir, "libForceCloseOreUI.so");
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!handle) {
        const char* error = dlerror();
        logError("Could not load ForceCloseOreUI: %s", error ? error : "unknown error");
        return;
    }
    logInfo("Loaded ForceCloseOreUI native hook");
}

__attribute__((constructor))
void JavaUIBridgeInit() {
    Dl_info info {};
    if (!dladdr(reinterpret_cast<void*>(&JavaUIBridgeInit), &info) || !info.dli_fname) {
        logError("Could not resolve Java UI Bridge library path");
        return;
    }

    const std::string modDir = parentPath(info.dli_fname);
    installResourcePack(modDir);
    loadForceCloseOreUI(modDir);
}
} // namespace
