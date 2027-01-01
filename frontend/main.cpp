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
#include <cstring>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <getopt.h>
#include <chrono>
#include <iostream>
#include <thread>
#include <stdexcept>
#include <string>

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
    engine mapred_engine (plugin_file, work_dir, subdir, parallel, buffer_size,
			  max_files);
    size_t bytes;
    bool first = true;
    std::chrono::high_resolution_clock::time_point start_time;    
    input_buffer* buffer = mapred_engine.prepare_input();
    FILE* fp = stdin;

    if (input_file.size())
    {
	fp = fopen (input_file.c_str(), "r");
	if (!fp)
	{
	    char err[80];
#ifdef _WIN32
		strerror_s(err, sizeof(err), errno);
#endif
		throw std::runtime_error
			(std::string("Can not open input file: ")
#ifndef _WIN32
			+ strerror_r(errno, err, sizeof(err))
#else
			= err
#endif
			);
	}
    }

    while ((bytes = fread(buffer->get() + buffer->end(), 1,
			  buffer->capacity() - buffer->end(), fp)) > 0)
    {
	buffer->end() += bytes;
	if (first)
	{
	    first = false;

	    // Skip any Windows style UTF-8 header
	    unsigned char u8header[] = {0xef, 0xbb, 0xbf};
	    if (buffer->end() - buffer->start() >= 3
		&& memcmp(buffer->get() + buffer->start(), u8header, 3) == 0)
	    {
		buffer->start() += 3;
	    }
	    start_time = std::chrono::high_resolution_clock::now();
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
	}

	buffer = mapred_engine.provide_input_data (buffer);
    }

    mapred_engine.complete_input (buffer);

    if (first) return; // no input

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
        << "  -i, --input FILE          Input file (default: standard input)\n"
        << "  -o, --output DIR          Write reduce results to a new directory (default: stdout)\n"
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
        {"output", required_argument, nullptr, 'o'},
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
        while ((option = getopt_long (argc, argv, "s:d:b:f:j:i:o:h", long_options, nullptr)) != -1)
        {
            switch (option)
            {
            case 's': subdir = optarg; break;
            case 'd': work_dir = optarg; break;
            case 'b': buffer_size_str = optarg; break;
            case 'f': max_files = parse_int (optarg, "max-open-files"); break;
            case 'j': parallel = static_cast<uint16_t> (parse_int (optarg, "threads")); break;
            case 'i': inputfile = optarg; break;
            case 'o':
                if (!*optarg) throw std::runtime_error ("Missing output directory");
                config.set_output_dir (optarg);
                break;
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
        if (map_only && !config.output_dir().empty())
            throw std::runtime_error ("Options --map-only and --output are mutually exclusive");
        if (map_only && subdir.empty())
            throw std::runtime_error ("Option --map-only cannot be used without --subdir");
        if (reduce_only && subdir.empty())
            throw std::runtime_error ("Option --reduce-only cannot be used without --subdir");

#ifndef _WIN32
        // The reduce-only input directory is scanned and removed by the engine.
        // Compare directories by identity so aliases and relative paths work.
        if (reduce_only && !config.output_dir().empty())
        {
            std::string path = config.output_dir();
            struct stat input, parent;
            if (stat ((work_dir + "/" + subdir).c_str(), &input) == 0 &&
                stat (dirname (&path[0]), &parent) == 0 &&
                input.st_dev == parent.st_dev && input.st_ino == parent.st_ino)
                throw std::runtime_error ("--output must be outside the reduce-only input directory");
        }
#endif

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
