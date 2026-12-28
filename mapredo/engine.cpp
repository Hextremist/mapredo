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

#include "config.h"

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#elif HAVE_IO_H
#include <io.h>
#ifndef X_OK
#define X_OK 1
#define W_OK 2
#define R_OK 4
#endif
#endif
#include <cstdio>
#include <cctype>
#include <iostream>
#include <fstream>
#include <future>
#include <stdexcept>

#include "engine.h"
#ifndef _WIN32
#include "directory.h"
#include "plugin_loader.h"
#else
#include "directory_win32.h"
#include "plugin_loader_win32.h"
#endif
#include "consumer.h"
#include "settings.h"
#include "compression.h"
#include "prefered_stdout_output.h"
#include "file_merger.h"
#include "errno_message.h"

engine::engine (const std::string& plugin,
		const std::string& tmpdir,
		const std::string& subdir,
		const uint16_t parallel,
		const size_t bytes_buffer,
		const int max_open_files) :
    _plugin_loader (plugin),
    _tmpdir (subdir.empty() ? tmpdir : (tmpdir + "/" + subdir)),
    _is_subdir (subdir.size()),
    _parallel (parallel),
    _bytes_buffer (bytes_buffer),
    _max_files (max_open_files),
    _buffer_trader (0x100000, parallel)
{
    if (access(tmpdir.c_str(), R_OK|W_OK|X_OK) != 0)
    {
	throw std::runtime_error (tmpdir + " needs to be a writable directory");
    }

    if (_is_subdir)
    {
	if (!directory::exists(_tmpdir)) directory::create (_tmpdir);
    }

    const auto& output_dir = settings::instance().output_dir();
    if (!output_dir.empty()) directory::create (output_dir);
}

engine::~engine()
{
    _buffer_trader.producer_finish();
    for (auto& consumer: _consumers) consumer.join_thread();
}

input_buffer*
engine::prepare_input()
{
    try
    {
	if (_next_buffer)
	{
	    throw std::runtime_error (std::string("engine::") + __FUNCTION__
				      + " shall only be called once");
	}
	_next_buffer = _buffer_trader.producer_get();

	for (uint16_t i = 0; i < _parallel; i++)
	{
	    _consumers.emplace_back (_plugin_loader.get(), _tmpdir, _is_subdir,
				     _parallel, i, _bytes_buffer,
				     settings::instance().reverse_sort());
	    _consumers.back().start_thread (_buffer_trader);
	}

	return _buffer_trader.producer_get();
    }
    catch (...)
    {
	_buffer_trader.producer_finish();
	throw;
    }
}

static void
transfer_end (input_buffer* current, input_buffer* next)
{
    const size_t start (current->start());
    char* buf (current->get());

    for (size_t i = current->end(); i > start; i--)
    {
	if (buf[i-1] == '\n')
	{
	    next->end() = current->end() - i;
	    if (next->end() > 0)
	    {
		memcpy (next->get(), buf + i, next->end());
		current->end() = i;
	    }
	    return;
	}
    }

    throw std::runtime_error ("No newlines found in input buffer: \""
			      + std::string(buf, current->end() - start)
			      + "\"");
}

static void wait_consumers (std::list<consumer>& consumers)
{
    for (auto& consumer: consumers)
    {
	consumer.join_thread();
	if (consumer.exception_ptr())
	{
	    std::rethrow_exception (consumer.exception_ptr());
	}
    }
}

input_buffer*
engine::provide_input_data (input_buffer* data)
{
    try
    {
	if (!_next_buffer)
	{
	    throw std::runtime_error
		("engine::prepare_sorting() must be called before"
		 " engine::provide_input_data()");
	}

	transfer_end (data, _next_buffer);
	auto* current = _next_buffer;
	_next_buffer = _buffer_trader.producer_swap (data);
	if (!_next_buffer) wait_consumers (_consumers);
	return current;
    }
    catch (...)
    {
	_buffer_trader.producer_finish();
	throw;
    }
}

void
engine::complete_input (input_buffer* data)
{
    try
    {
	if (data->start() != data->end()) _buffer_trader.producer_swap (data);
	_buffer_trader.producer_finish();
    }
    catch (...)
    {
	_buffer_trader.producer_finish();
	throw;
    }
    wait_consumers (_consumers);
}

void
engine::reduce()
{
    for (size_t i = 0; i < _parallel; i++)
    {
	std::list<std::string> tmpfiles;

	for (auto& consumer: _consumers)
	{
	    consumer.append_tmpfiles (i, tmpfiles);
	}
	if (tmpfiles.size() == 1 && settings::instance().sort_output())
	{
	    _files_final_merge.emplace_back (tmpfiles.front());
	}
	else if (tmpfiles.size())
	{
	    _mergers.emplace_back
		(file_merger(_plugin_loader.get(),
			     std::move(tmpfiles),
			     _tmpdir, _unique_id++,
			     _max_files/_parallel));
	}
    }
    _consumers.clear();

    auto& mapreducer (_plugin_loader.get());
    if (settings::instance().sort_output()) merge_sorted (mapreducer);
    else merge_grouped (mapreducer);
}

void
engine::reduce_existing_files()
{
    if (!_is_subdir)
    {
	throw std::logic_error
	    ("Subdir need to be set for reduce only processing");
    }

    try
    {
	std::vector<std::list<std::string>> lists;
	directory dir (_tmpdir);

	lists.resize (_parallel);

	for (const auto& file: dir)
	{
	    const char *period = strchr (file, '.');

	    if (!period || period[1] != 'h' || !isdigit(period[2]))
	    {
		throw std::runtime_error (std::string("Invalid tmpfile name ")
					  + file);
	    }
	    lists[atoi(period+2)%_parallel].push_back (_tmpdir + "/" + file);
	}

	for (auto& tmpfiles: lists)
	{
	    if (tmpfiles.size() == 1 && settings::instance().sort_output())
	    {
		_files_final_merge.push_back (tmpfiles.front());
	    }
	    else if (tmpfiles.size())
	    {
		_mergers.push_back
		    (file_merger
		     (_plugin_loader.get(),
		      static_cast<std::list<std::string>&&>(tmpfiles),
		      _tmpdir, _unique_id++, _max_files/_parallel));
	    }
	}

	auto& mapreducer (_plugin_loader.get());

	if (settings::instance().sort_output()) merge_sorted (mapreducer);
	else merge_grouped (mapreducer);
    }
    catch (...)
    {
	if (!settings::instance().keep_tmpfiles())
	{
	    directory::remove(_tmpdir, true);
	}
	throw;
    }

    if (!settings::instance().keep_tmpfiles())
    {
	directory::remove(_tmpdir);
    }
}

void
engine::merge_grouped (mapredo::base& mapreducer)
{
    auto iter = _mergers.begin();

    if (_files_final_merge.empty())
    {
	if (_mergers.empty()) return;
	if (_mergers.size() == 1)
	{
	    iter->merge();
	    return;
	}
    }

    // Each partition can write its result directly, without a stdout sink
    // or a second pass over the result files.
    if (!settings::instance().output_dir().empty())
    {
	std::vector<std::future<void>> writers;
	for (auto& merger: _mergers)
	{
	    writers.push_back (std::async (std::launch::async,
					   &file_merger::merge, &merger));
	}
	for (auto& writer: writers) writer.get();
	_mergers.clear();
	return;
    }

    prefered_stdout_output prefered_sink;
    std::vector<std::future<std::string>> results;
    results.resize (_mergers.size());
    auto riter = results.begin();

    for (auto& merger: _mergers) // process files in parallel
    {
	*riter++ = std::async (std::launch::async,
			       &file_merger::merge_to_file,
			       &merger, &prefered_sink);
    }

    for (iter = _mergers.begin(), riter = results.begin();
	 iter != _mergers.end(); ++iter, ++riter)
    {
	std::string res (riter->get()); // wait for the results to tick in
	if (iter->exception_ptr())
	{
	    std::rethrow_exception(iter->exception_ptr());
	}
        _files_final_merge.emplace_back (res);
    }
    _mergers.clear();

    output_final_files();
    _files_final_merge.clear();
}

void
engine::merge_sorted (mapredo::base& mapreducer)
{
    std::vector<std::future<std::list<std::string>>> results;
    results.resize (_mergers.size());
    auto iter = _mergers.begin();
    auto riter = results.begin();

    if (_files_final_merge.empty())
    {
	if (_mergers.empty()) return;
	if (_mergers.size() == 1)
	{
	    iter->merge();
	    return;
	}
    }

    for (; iter != _mergers.end(); ++iter, ++riter)
    {
	auto& merger (*iter);

	*riter = std::async (std::launch::async,
			     &file_merger::merge_to_files,
			     &merger);
    }

    for (iter = _mergers.begin(), riter = results.begin();
	 iter != _mergers.end(); iter++, riter++)
    {
	if (iter->exception_ptr())
	{
	    std::rethrow_exception(iter->exception_ptr());
	}
	for (auto& entry: riter->get())
	{
	    _files_final_merge.push_back (entry);
	}
    }
    _mergers.clear();

    file_merger merger
	(mapreducer,
	 static_cast<std::list<std::string>&&>(_files_final_merge),
	 _tmpdir, _unique_id, _max_files);
    merger.merge();

    _files_final_merge.clear();
}

void
engine::output_final_files()
{
    static const size_t bufsize = 0x10000;
    std::unique_ptr<char[]> buf (new char[bufsize]); 
    std::unique_ptr<char[]> cbuf;
    std::unique_ptr<compression> compressor;

    if (settings::instance().compressed())
    {
	cbuf.reset (new char[0x15000]);
	compressor.reset (new compression());
    }

    for (auto& file: _files_final_merge)
    {
	size_t bytes;
	FILE *fp = fopen (file.c_str(), "rb");

	if (!fp)
	{
	    throw std::runtime_error
		(errno_message("Can not open " + file, errno));
	}
#ifndef _WIN32
	if (!settings::instance().keep_tmpfiles()) unlink (file.c_str());
#endif

	if (settings::instance().compressed())
	{
	    size_t start = 0;
	    size_t end = 0;
	    size_t insize;
	    size_t outsize = bufsize;

	    while ((bytes = fread(cbuf.get() + end,
				  1, 0x15000 - end, fp)) > 0)
	    {
		end += bytes;
		insize = end;

		while (insize > 0
		       && compressor->inflate (cbuf.get() + start, insize,
					       buf.get(), outsize))
		{
		    fwrite (buf.get(), outsize, 1, stdout);
		    start += insize;
		    insize = end - start;
		    outsize = bufsize;
		}

		if (insize == 0) start = end = 0;
		else
		{
		    end -= start;
		    memmove (cbuf.get(), cbuf.get() + start, end);
		    start = 0;
		}
	    }
	}
	else
	{
	    size_t bytes;
	    
	    while ((bytes = fread(buf.get(), 1, bufsize, fp)) > 0)
	    {
		fwrite (buf.get(), bytes, 1, stdout);
	    }
	}
	fclose (fp);
#ifdef _WIN32
	if (!settings::instance().keep_tmpfiles()) unlink (file.c_str());
#endif
    }
}
