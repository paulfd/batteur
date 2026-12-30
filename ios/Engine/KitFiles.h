#pragma once
#include "Engine.h"
#include <sfizz.h>
#include <cstdio>
#include <filesystem>
#include <sys/stat.h>
#include <unistd.h>

// sfizz resolves the SFZ, includes and samples synchronously on the loader.
// Streaming can reopen samples much later, after access to Files has ended.
struct KitFiles {
    std::filesystem::path root;
    BTCopyKitFile copy;
    void* context;

    static bool resolve(void* opaque, const char* name, const char**, int64_t*)
    {
        auto& files = *static_cast<KitFiles*>(opaque);
        const std::filesystem::path path(name);
        if (path.empty() || path.is_absolute())
            return false;

        for (const auto& part : path)
            if (part == "..")
                return false;

        std::error_code error;
        if (std::filesystem::is_regular_file(files.root / path, error))
            return true;

        return files.copy && files.copy(files.context, name);
    }

    static void* open(void* opaque, const char* name)
    {
        auto& files = *static_cast<KitFiles*>(opaque);
        return std::fopen((files.root / name).c_str(), "rb");
    }

    static int64_t read(void*, void* file, uint64_t offset, void* buffer, size_t count)
    {
        return pread(fileno(static_cast<FILE*>(file)), buffer, count, offset);
    }

    static int64_t size(void*, void* file)
    {
        struct stat info;
        return fstat(fileno(static_cast<FILE*>(file)), &info) == 0 ? info.st_size : -1;
    }

    static void close(void*, void* file) { std::fclose(static_cast<FILE*>(file)); }
    static void release(void* opaque) { delete static_cast<KitFiles*>(opaque); }

    static bool load(sfizz_synth_t* synth, const char* root, const char* sfz,
        BTCopyKitFile copy, void* context)
    {
        const sfizz_file_callbacks_t callbacks { resolve, open, read, size, close, release };
        auto* files = new KitFiles { root, copy, context };
        auto* source = sfizz_create_file_source(&callbacks, files);
        if (!source) {
            delete files;

            return false;
        }
        const bool loaded = sfizz_load_file_from_source(synth, sfz, source);
        files->copy = nullptr;
        files->context = nullptr;
        sfizz_free_file_source(source);

        // A partial kit can load successfully while dropping entire regions.
        sfizz_value_t missing {};
        return loaded && sfizz_query_instrument(synth, "/num_missing_files", &missing)
            && missing.i == 0;
    }
};
