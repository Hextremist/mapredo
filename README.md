mapredo
=======

*Mapreducing at the speed of C*

### Overview

Mapredo is C++11 based software inspired by Google's famous MapReduce paper, with focus on small to medium sized data.  Some of the features are:

- Speedy, does word count of the collected works of Shakespeare in ~200ms on a 2010 i5 gen 1 laptop
- Easy to use, can be pipelined and used with command line tools
- Compression support (snappy)
- Runs on modern Linux distros (gcc) and Windows (Visual Studio)
- Does not require any configuration, just install and run
- Ruby wrapper for more complex analyses 

Some of the current limitations are:

- No scale-out to multiple servers
- Can not be natively embedded into other processing frameworks, but pipes may be used
- Windows (MSVC) port not up-to-date
- Not tested on other UNIX like systems, including OS X

### Requirements

    * CMake
    * GTest
    * Doxygen
    * Snappy
    * getopt_long (provided by the platform C library)

### Installation (linux)

    mkdir build && cd build
    cmake -DCMAKE_INSTALL_PREFIX=/usr ..
    make
    sudo make install
    
### Mini-HOWTO

    wget https://www.gutenberg.org/files/100/100-0.txt
    cat 100-0.txt | mapredo wordcount
    cat 100-0.txt | mapredo wordcount | mapredo --sort numvalue

### Saving reduce results

    mapredo --output counts wordcount < 100-0.txt
    mapredo --sort --no-compression -o sorted-counts wordcount < 100-0.txt

`-o DIR` or `--output DIR` creates a new directory and leaves stdout empty.
Use a fresh path for each run. Each non-empty partition produces a
`part-N.snappy` file in Mapredo's block format (a 32-bit little-endian
compressed length followed by a Snappy block). Use `--no-compression` for
plain text files named `part-N`.

`--sort` and `--rsort` produce a single globally sorted part. You can also
use `--output` with `--reduce-only` by writing outside the temporary input
directory. Without `--output`, results go to stdout.
