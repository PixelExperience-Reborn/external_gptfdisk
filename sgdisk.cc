// sgdisk.cc
// Command-line-based version of gdisk. This program is named after sfdisk,
// and it can serve a similar role (easily scripted, etc.), but it's used
// strictly via command-line arguments, and it doesn't bear much resemblance
// to sfdisk in actual use.
//
// by Rod Smith, project began February 2009; sgdisk begun January 2010.

/* This program is copyright (c) 2009-2011 by Roderick W. Smith. It is distributed
  under the terms of the GNU GPL version 2, as detailed in the COPYING file. */

#include <iostream>
#include <fstream>
#include <string.h>
#include <string>
#include <iostream>
#include <sstream>
#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

#include "sgdisk.h"
#include "gptcl.h"

using namespace std;

#define MAX_OPTIONS 50

namespace {

/*
 * Sends stdout and stderr to /dev/null while the partition table is read (the
 * underlying library prints to both) and restores them on every return: the
 * caller is a long-running process (recovery) that logs to them.
 */
class SilenceStdio {
  public:
    SilenceStdio()
        : stdout_fd_(fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 0)),
          stderr_fd_(fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 0)) {
        flush();
        int null_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
        if (null_fd >= 0) {
            if (stdout_fd_ >= 0) dup2(null_fd, STDOUT_FILENO);
            if (stderr_fd_ >= 0) dup2(null_fd, STDERR_FILENO);
            close(null_fd);
        }
    }
    ~SilenceStdio() {
        flush();
        restore(stdout_fd_, STDOUT_FILENO);
        restore(stderr_fd_, STDERR_FILENO);
    }
    SilenceStdio(const SilenceStdio&) = delete;
    SilenceStdio& operator=(const SilenceStdio&) = delete;

  private:
    static void flush() {
        cout.flush();
        cerr.flush();
        fflush(stdout);
        fflush(stderr);
    }
    static void restore(int saved, int fd) {
        if (saved >= 0) {
            dup2(saved, fd);
            close(saved);
        }
    }
    const int stdout_fd_;
    const int stderr_fd_;
};

}  // namespace

int sgdisk_read(const char* device, sgdisk_partition_table& ptbl,
                vector<sgdisk_partition>& partitions) {
    BasicMBRData mbrData;
    GPTData gptData;
    GPTPart partData;

    SilenceStdio silence;

    if (!mbrData.ReadMBRData((string) device)) {
        cerr << "Failed to read MBR" << endl;
        return 8;
    }

    switch (mbrData.GetValidity()) {
    case mbr:
        ptbl.type = MBR;
        ptbl.guid.clear();
        for (size_t i = 0; i < MAX_MBR_PARTS; i++) {
            if (mbrData.GetLength(i) > 0) {
                char typebuf[2+8+1];
                sprintf(typebuf, "%x", (unsigned int)mbrData.GetType(i));
                sgdisk_partition part;
                part.num = i + 1;
                part.type = typebuf;
                partitions.push_back(part);
            }
        }
        break;
    case hybrid:
    case gpt:
        gptData.JustLooking();
        if (!gptData.LoadPartitions((string) device)) {
            cerr << "Failed to read GPT" << endl;
            return 9;
        }

        ptbl.type = GPT;
        ptbl.guid = gptData.GetDiskGUID().AsString();
        for (size_t i = 0; i < gptData.GetNumParts(); i++) {
            partData = gptData[i];
            if (partData.GetFirstLBA() > 0) {
                sgdisk_partition part;
                part.num = i + 1;
                part.type = partData.GetType().AsString();
                part.guid = partData.GetUniqueGUID().AsString();
                part.name = partData.GetDescription();
                partitions.push_back(part);
            }
        }
        break;
    default:
        cerr << "Unknown partition table" << endl;
        return 10;
    }

    return 0;
}

/*
 * Dump partition details in a machine readable format:
 *
 * DISK [mbr|gpt] [guid]
 * PART [n] [type] [guid]
 */
static int android_dump(const char* device) {
    sgdisk_partition_table ptbl;
    vector<sgdisk_partition> partitions;
    int rc = sgdisk_read(device, ptbl, partitions);
    if (rc == 0) {
        stringstream res;
        switch (ptbl.type) {
        case MBR:
            res << "DISK mbr" << endl;
            for (auto& part : partitions) {
                res << "PART " << part.num << " " << part.type << endl;
            }
            break;
        case GPT:
            res << "DISK gpt " << ptbl.guid << endl;
            for (auto& part : partitions) {
                res << "PART " << part.num << " " << part.type << " "
                    << part.guid << " " << part.name << endl;
            }
            break;
        default:
            return 10;
        }
        string partStr = res.str();
        write(STDOUT_FILENO, partStr.c_str(), partStr.length());
    }
    return rc;
}

int main(int argc, char *argv[]) {
    for (int i = 0; i < argc; i++) {
        if (!strcmp("--android-dump", argv[i])) {
            return android_dump(argv[i + 1]);
        }
    }

    GPTDataCL theGPT;
    return theGPT.DoOptions(argc, argv);
}
