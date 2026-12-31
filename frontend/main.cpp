/*
 * mapredo
 * Copyright (C) 2015 Kjell Irgens <hextremist@gmail.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 */

#ifndef _WIN32
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libgen.h>
#include <dlfcn.h>
#else
#include <windows.h>
#endif
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <getopt.h>
#include <chrono>
#include <iostream>
#include <memory>
#include <thread>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <mapredo/settings.h>
#include <mapredo/engine.h>
#include <mapredo/base.h>
#include <mapredo/buffer_trader.h>
#ifndef _WIN32
#include <mapredo/plugin_loader.h>
#include <mapredo/directory.h>
#else
#include <mapredo/plugin_loader_win32.h>
#include <mapredo/directory_win32.h>
typedef DWORD ssize_t;
#endif

static double duration (std::chrono::high_resolution_clock::time_point& time)
{
    auto now (std::chrono::high_resolution_clock::now());
    auto duration = std::chrono::duration_cast<std::chrono::duration<double>>
	(now - time);
    time = now;
    return duration.count();
}

static void reduce (const std::string& plugin_file,
		    const std::string& work_dir,
		    const std::string& subdir,
		    const bool verbose,
		    const uint16_t parallel,
		    const int max_files)
{
    if (verbose)
    {
	std::ostringstream stream;
	
	stream << plugin_file << ":\n"
	       << " Using working directory " << work_dir << "\n"
	       << " Using " << parallel << " threads, with HW concurrency at "
	       << std::thread::hardware_concurrency() << "\n";
	std::cerr << stream.str();
    }

    engine mapred_engine (plugin_file, work_dir, subdir, parallel, 0,
			  max_files);
    auto start_time (std::chrono::high_resolution_clock::now());

    mapred_engine.reduce_existing_files();

    if (verbose)
    {
	std::cerr << "Merging finished in " << std::fixed
		  << duration (start_time) << "s\n";
    }
}

static std::vector<std::string> input_files (const std::string& path)
{
    if (path.empty() || !directory::exists (path)) return {path};

    std::vector<std::string> files;
    for (const char* name: directory (path))
    {
        if (name[0] == '.') continue;
        const std::string file = path + "/" + name;
#ifdef _WIN32
        const DWORD attr = GetFileAttributesA (file.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
            throw std::system_error (GetLastError(), std::system_category(),
                                     "Can not inspect " + file);
        if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
#else
        struct stat info;
        if (lstat (file.c_str(), &info) != 0)
            throw std::system_error (errno, std::generic_category(),
                                     "Can not inspect " + file);
        if (!S_ISREG(info.st_mode)) continue;
#endif
        files.push_back (file);
    }
    std::sort (files.begin(), files.end());
    return files;
}

static bool read_input (engine& mapper, input_buffer*& buffer,
                        const std::string& path)
{
    std::unique_ptr<FILE, int (*)(FILE*)> file (
        path.empty() ? nullptr : fopen (path.c_str(), "r"), fclose);
    if (!path.empty() && !file)
        throw std::system_error (errno, std::generic_category(),
                                 "Can not open input file " + path);
    FILE* fp = file ? file.get() : stdin;

    bool has_input = false;
    for (;;)
    {
        const size_t space = buffer->capacity() - buffer->end();
        const size_t bytes = fread (buffer->get() + buffer->end(), 1, space, fp);
        if (ferror (fp))
            throw std::system_error (errno, std::generic_category(),
                                     "Can not read " + (path.empty() ? "stdin" : path));

        // Each file can have its own UTF-8 header.
        if (!has_input && bytes >= 3 && memcmp (buffer->get(), "\xef\xbb\xbf", 3) == 0)
            buffer->start() = 3;
        buffer->end() += bytes;
        if (buffer->end() == buffer->start())
        {
            buffer->start() = buffer->end() = 0;
            return has_input;
        }

        // Finish the last record before handing the buffer to the next file.
        if (bytes < space && buffer->get()[buffer->end() - 1] != '\n')
            buffer->get()[buffer->end()++] = '\n';
        buffer = mapper.provide_input_data (buffer);
        if (bytes < space) return true;
        has_input = true;
    }
}

static void run (const std::string& plugin_file,
		 const std::string& input_file,
		 const std::string& work_dir,
		 const std::string& subdir,
		 const bool verbose,
		 const size_t buffer_size,
		 const uint16_t parallel,
		 const int max_files,
		 const bool map_only)
{
    const auto files = input_files (input_file);
    engine mapred_engine (plugin_file, work_dir, subdir, parallel, buffer_size,
                          max_files);
    input_buffer* buffer = mapred_engine.prepare_input();
    auto start_time = std::chrono::high_resolution_clock::now();
    if (verbose)
    {
        std::ostringstream stream;

        stream << plugin_file << ":\n"
               << " Using working directory " << work_dir << "\n"
               << " Sort buffer size is " << buffer_size << " bytes.\n"
               << " Using " << parallel << " threads,  with HW"
               << " concurrency at "
               << std::thread::hardware_concurrency() << "\n";
        std::cerr << stream.str();
    }

    bool has_input = false;
    for (const auto& file: files)
    {
        if (read_input (mapred_engine, buffer, file)) has_input = true;
    }
    mapred_engine.complete_input (buffer);
    if (!has_input) return;

    if (verbose)
    {
	std::cerr << "Sorting finished in " << std::fixed
		  << duration (start_time) << "s\n";
    }
    
    if (!map_only)
    {
	mapred_engine.reduce();
	if (verbose)
	{
	    std::cerr << "Merging finished in " << std::fixed
		      << duration (start_time) << "s\n";
	}
    }
}

static std::string get_default_workdir()
{
    return TMPDIR;
}

static void usage (const char* program)
{
    std::cout
        << "Usage: " << program << " [options] plugin\n"
        << "Map-reduce engine for small/medium data\n\n"
        << "Options:\n"
        << "  -s, --subdir DIR          Subdirectory to use\n"
        << "  -d, --work-dir DIR        Working directory to use\n"
        << "  -b, --buffer-size SIZE    Buffer size to use\n"
        << "  -f, --max-open-files N    Maximum number of open files\n"
        << "  -j, --threads N           Number of threads to use\n"
        << "  -i, --input PATH          Input file or directory (default: standard input)\n"
        << "      --verbose             Verbose output\n"
        << "      --no-compression      Disable compression\n"
        << "      --keep-tmpfiles       Keep temporary files after completion\n"
        << "      --map-only            Only perform the mapping stage\n"
        << "      --reduce-only         Only perform the reduce stage\n"
        << "      --sort                Sort keys in final output\n"
        << "      --rsort               Reverse sort keys in final output\n"
        << "  -h, --help                Show this help\n"
        << "      --version             Show version\n";
}

static int parse_int (const char* value, const char* option)
{
    char* end = nullptr;
    errno = 0;
    long result = std::strtol (value, &end, 10);
    if (errno || end == value || *end || result < INT_MIN || result > INT_MAX)
        throw std::runtime_error (std::string("Invalid value for --") + option + ": " + value);
    return static_cast<int> (result);
}

int
main (int argc, char* argv[])
{
    int64_t buffer_size;
    std::string buffer_size_str = "2M";
    uint16_t parallel = std::thread::hardware_concurrency() + 1;
    int max_files = 20 * parallel;
    bool no_compression = false;
    bool verbose = false;
    bool keep_tmpfiles = false;
    bool map_only = false;
    bool reduce_only = false;
    bool sort = false;
    bool reverse_sort = false;
    std::string subdir;
    std::string work_dir = get_default_workdir();
    std::string inputfile;

    settings& config (settings::instance());

    char* env = getenv ("MAPREDO_THREADS");
    if (env) parallel = atoi (env);

    env = getenv ("MAPREDO_MAX_OPEN_FILES");
    if (env) max_files = atoi (env);

    env = getenv ("MAPREDO_BUFFER_SIZE");
    if (env) buffer_size_str = env;

    env = getenv ("MAPREDO_COMPRESSION");
    if (env) no_compression = (env[0] == '0' || env[0] == 'f' || env[0] == 'F');

    env = getenv ("MAPREDO_VERBOSE");
    if (env) verbose = (env[0] != '0' && env[0] != 'f' && env[0] != 'F');

    enum {
        OPT_VERBOSE = 256,
        OPT_NO_COMPRESSION,
        OPT_KEEP_TMPFILES,
        OPT_MAP_ONLY,
        OPT_REDUCE_ONLY,
        OPT_SORT,
        OPT_RSORT,
        OPT_VERSION
    };

    const option long_options[] = {
        {"subdir", required_argument, nullptr, 's'},
        {"work-dir", required_argument, nullptr, 'd'},
        {"buffer-size", required_argument, nullptr, 'b'},
        {"max-open-files", required_argument, nullptr, 'f'},
        {"threads", required_argument, nullptr, 'j'},
        {"input", required_argument, nullptr, 'i'},
        {"verbose", no_argument, nullptr, OPT_VERBOSE},
        {"no-compression", no_argument, nullptr, OPT_NO_COMPRESSION},
        {"keep-tmpfiles", no_argument, nullptr, OPT_KEEP_TMPFILES},
        {"map-only", no_argument, nullptr, OPT_MAP_ONLY},
        {"reduce-only", no_argument, nullptr, OPT_REDUCE_ONLY},
        {"sort", no_argument, nullptr, OPT_SORT},
        {"rsort", no_argument, nullptr, OPT_RSORT},
        {"help", no_argument, nullptr, 'h'},
        {"version", no_argument, nullptr, OPT_VERSION},
        {nullptr, 0, nullptr, 0}
    };

    try
    {
        opterr = 0;
        int option;
        while ((option = getopt_long (argc, argv, "s:d:b:f:j:i:h", long_options, nullptr)) != -1)
        {
            switch (option)
            {
            case 's': subdir = optarg; break;
            case 'd': work_dir = optarg; break;
            case 'b': buffer_size_str = optarg; break;
            case 'f': max_files = parse_int (optarg, "max-open-files"); break;
            case 'j': parallel = static_cast<uint16_t> (parse_int (optarg, "threads")); break;
            case 'i': inputfile = optarg; break;
            case 'h': usage (argv[0]); return 0;
            case OPT_VERBOSE: verbose = true; break;
            case OPT_NO_COMPRESSION: no_compression = true; break;
            case OPT_KEEP_TMPFILES: keep_tmpfiles = true; break;
            case OPT_MAP_ONLY: map_only = true; break;
            case OPT_REDUCE_ONLY: reduce_only = true; break;
            case OPT_SORT: sort = true; break;
            case OPT_RSORT: reverse_sort = true; break;
            case OPT_VERSION:
                std::cout << PACKAGE_VERSION << '\n';
                return 0;
            default:
                usage (argv[0]);
                throw std::runtime_error ("Unknown or incomplete command-line option");
            }
        }

        if (optind >= argc)
            throw std::runtime_error ("Missing plugin file");
        if (optind + 1 != argc)
            throw std::runtime_error (std::string("Unexpected argument: ") + argv[optind + 1]);
        const std::string plugin_path = argv[optind];

        buffer_size = config.parse_size (buffer_size_str);

        if (!directory::exists (work_dir))
            throw std::runtime_error ("The working directory '" + work_dir + "' does not exist");
        if (max_files < 3)
            throw std::runtime_error ("Can not work with less than 3 files");
        if (reduce_only && map_only)
            throw std::runtime_error ("Options --map-only and --reduce-only are mutually exclusive");
        if (sort && reverse_sort)
            throw std::runtime_error ("Options --sort and --rsort are mutually exclusive");
        if (map_only && subdir.empty())
            throw std::runtime_error ("Option --map-only cannot be used without --subdir");
        if (reduce_only && subdir.empty())
            throw std::runtime_error ("Option --reduce-only cannot be used without --subdir");

        if (verbose) config.set_verbose();
        if (!no_compression) config.set_compressed();
        if (keep_tmpfiles) config.set_keep_tmpfiles();
        if (sort) config.set_sort_output();
        if (reverse_sort) config.set_reverse_sort();

        if (reduce_only)
            reduce (plugin_path, work_dir, subdir, verbose, parallel, max_files);
        else
            run (plugin_path, inputfile, work_dir, subdir, verbose,
                 buffer_size, parallel, max_files, map_only);
    }
    catch (const std::exception& e)
    {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}
