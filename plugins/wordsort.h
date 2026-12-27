/*** -*- C++ -*- *********************************************************/

#ifndef _HEXTREME_WORDSORT_H
#define _HEXTREME_WORDSORT_H

#include <mapredo/mapreducer.h>

/**
 * Class used to sort words on popularity.
 */
class wordsort final : public mapredo::mapreducer<int64_t>
{
public:
    void setup_configuration (mapredo::configuration& config) override {
	config.sort_output = true;
    }

    void map (char* line, const int length, mapredo::mcollector& output);
    void reduce (int64_t key, vlist& values, mapredo::rcollector& output);
};

#endif
