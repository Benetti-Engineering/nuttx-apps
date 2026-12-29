/****************************************************************************
 * apps/examples/pssi/pssi_main.c
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <arch/chip/pssi.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PSSI_DEVPATH   "/dev/pssi0"
#define PSSI_MAXSIZE   4096

/****************************************************************************
 * Private Data
 ****************************************************************************/

static uint32_t g_buffer[PSSI_MAXSIZE / sizeof(uint32_t)];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void show_usage(FAR const char *progname)
{
  fprintf(stderr,
          "Usage: %s [-w 8|16] [-d l|h] [-r l|h] [-e r|f] [-t ms] "
          "tx|rx [bytes] [count]\n"
          "  -w  data lines (default 8)\n"
          "  -d  enable DE, active low or high\n"
          "  -r  enable RDY, active low or high\n"
          "  -e  PDCK edge where the data are valid (default r)\n"
          "  -t  timeout in ms (0: wait forever)\n"
          "  tx  transmit a counting pattern, count times\n"
          "  rx  receive and dump, count times\n"
          "  bytes: multiple of 4, at most %d (default 64)\n",
          progname, PSSI_MAXSIZE);
}

static int signal_arg(FAR const char *arg)
{
  if (strcmp(arg, "l") == 0)
    {
      return PSSI_SIGNAL_ACTIVE_LOW;
    }
  else if (strcmp(arg, "h") == 0)
    {
      return PSSI_SIGNAL_ACTIVE_HIGH;
    }

  return -1;
}

static void dump(FAR const uint8_t *buf, size_t len)
{
  size_t i;

  for (i = 0; i < len; i++)
    {
      printf("%02x%c", buf[i], (i % 16) == 15 || i + 1 == len ? '\n' : ' ');
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR uint8_t *buf = (FAR uint8_t *)g_buffer;
  unsigned long width = 8;
  int de = PSSI_SIGNAL_DISABLED;
  int rdy = PSSI_SIGNAL_DISABLED;
  int edge = PSSI_EDGE_RISING;
  long timeout = -1;
  size_t size = 64;
  int count = 1;
  bool tx;
  ssize_t ret;
  size_t i;
  int fd;
  int opt;
  int n;

  while ((opt = getopt(argc, argv, "w:d:r:e:t:")) != ERROR)
    {
      switch (opt)
        {
          case 'w':
            width = strtoul(optarg, NULL, 0);
            break;

          case 'd':
            de = signal_arg(optarg);
            break;

          case 'r':
            rdy = signal_arg(optarg);
            break;

          case 'e':
            edge = -1;
            if (strcmp(optarg, "f") == 0)
              {
                edge = PSSI_EDGE_FALLING;
              }
            else if (strcmp(optarg, "r") == 0)
              {
                edge = PSSI_EDGE_RISING;
              }
            break;

          case 't':
            timeout = strtol(optarg, NULL, 0);
            break;

          default:
            show_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

  if (optind >= argc || de < 0 || rdy < 0 || edge < 0 ||
      (strcmp(argv[optind], "tx") != 0 && strcmp(argv[optind], "rx") != 0))
    {
      show_usage(argv[0]);
      return EXIT_FAILURE;
    }

  tx = strcmp(argv[optind++], "tx") == 0;

  if (optind < argc)
    {
      size = strtoul(argv[optind++], NULL, 0);
    }

  if (optind < argc)
    {
      count = atoi(argv[optind++]);
    }

  if (size == 0 || size > PSSI_MAXSIZE || (size & 3) != 0 || count < 1)
    {
      show_usage(argv[0]);
      return EXIT_FAILURE;
    }

  fd = open(PSSI_DEVPATH, tx ? O_WRONLY : O_RDONLY);
  if (fd < 0)
    {
      fprintf(stderr, "ERROR: open %s: %d\n", PSSI_DEVPATH, errno);
      return EXIT_FAILURE;
    }

  if (ioctl(fd, PSSIIOC_SETWIDTH, width) < 0 ||
      ioctl(fd, PSSIIOC_SETDE, de) < 0 ||
      ioctl(fd, PSSIIOC_SETRDY, rdy) < 0 ||
      ioctl(fd, PSSIIOC_SETEDGE, edge) < 0 ||
      (timeout >= 0 && ioctl(fd, PSSIIOC_SETTIMEOUT, timeout) < 0))
    {
      fprintf(stderr, "ERROR: ioctl: %d\n", errno);
      close(fd);
      return EXIT_FAILURE;
    }

  for (n = 0; n < count; n++)
    {
      if (tx)
        {
          /* Bytes 0, 1, 2, ... continuing from one buffer to the next */

          for (i = 0; i < size; i++)
            {
              buf[i] = (uint8_t)(n * size + i);
            }

          ret = write(fd, buf, size);
        }
      else
        {
          memset(buf, 0, size);
          ret = read(fd, buf, size);
        }

      if (ret < 0)
        {
          fprintf(stderr, "ERROR: %s: %d\n", tx ? "write" : "read", errno);
          break;
        }

      printf("%s %zd bytes\n", tx ? "Sent" : "Received", ret);
      if (!tx)
        {
          dump(buf, ret);
        }
    }

  close(fd);
  return n == count ? EXIT_SUCCESS : EXIT_FAILURE;
}
