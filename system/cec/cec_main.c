/****************************************************************************
 * apps/system/cec/cec_main.c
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
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/cec/cec.h>

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct cec_opcode_s
{
  uint8_t opcode;
  FAR const char *name;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct cec_opcode_s g_opcodes[] =
{
  { 0x00, "Feature Abort" },
  { 0x04, "Image View On" },
  { 0x36, "Standby" },
  { 0x44, "User Control Pressed" },
  { 0x45, "User Control Released" },
  { 0x46, "Give OSD Name" },
  { 0x47, "Set OSD Name" },
  { 0x80, "Routing Change" },
  { 0x82, "Active Source" },
  { 0x83, "Give Physical Address" },
  { 0x84, "Report Physical Address" },
  { 0x85, "Request Active Source" },
  { 0x87, "Device Vendor ID" },
  { 0x8c, "Give Device Vendor ID" },
  { 0x8f, "Give Device Power Status" },
  { 0x90, "Report Power Status" },
  { 0x9e, "CEC Version" },
  { 0x9f, "Get CEC Version" },
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void cec_usage(FAR const char *progname)
{
  fprintf(stderr,
          "Usage: %s [-d <dev>] <command> [args]\n"
          "  caps                     Show the device capabilities\n"
          "  addr [<la>...|none]      Show or set the logical addresses\n"
          "  claim <la>...            Poll each address, claim the first "
          "free one\n"
          "  poll <la>                Send a polling message\n"
          "  send [-i <la>] <dest> [<opcode> [<operand>...]]\n"
          "                           Send a frame (bytes in hex)\n"
          "  monitor [-a] [<count>]   Print received frames (-a: all "
          "frames)\n"
          "Default device: %s.  <la> is 0..14, <dest> 0..15 (15: "
          "broadcast).\n",
          progname, CONFIG_SYSTEM_CEC_DEVNAME);
}

static int cec_parse_la(FAR const char *str, int max)
{
  FAR char *end;
  long la = strtol(str, &end, 0);

  if (*str == '\0' || *end != '\0' || la < 0 || la > max)
    {
      fprintf(stderr, "Invalid logical address: %s\n", str);
      return -1;
    }

  return (int)la;
}

static FAR const char *cec_opname(uint8_t opcode)
{
  size_t i;

  for (i = 0; i < sizeof(g_opcodes) / sizeof(g_opcodes[0]); i++)
    {
      if (g_opcodes[i].opcode == opcode)
        {
          return g_opcodes[i].name;
        }
    }

  return NULL;
}

static void cec_print(FAR const char *prefix, FAR const struct cec_msg_s *m)
{
  FAR const char *name;
  int i;

  printf("%s %x -> %x:", prefix, CEC_MSG_INITIATOR(m),
         CEC_MSG_DESTINATION(m));
  for (i = 1; i < m->len; i++)
    {
      printf(" %02x", m->msg[i]);
    }

  if (m->len == 1)
    {
      printf(" (poll)");
    }
  else if ((name = cec_opname(m->msg[1])) != NULL)
    {
      printf(" (%s)", name);
    }

  printf("\n");
}

static int cec_send(int fd, FAR const struct cec_msg_s *m)
{
  ssize_t ret = write(fd, m, sizeof(*m));

  if (ret < 0)
    {
      return -errno;
    }

  return 0;
}

static int cec_first_la(int fd)
{
  uint16_t logaddrs = 0;
  int la;

  ioctl(fd, CEC_G_LOGADDRS, (unsigned long)(uintptr_t)&logaddrs);
  for (la = 0; la < 15; la++)
    {
      if ((logaddrs & (1 << la)) != 0)
        {
          return la;
        }
    }

  return CEC_LOG_ADDR_UNREGISTERED;
}

static int cec_cmd_caps(int fd)
{
  struct cec_caps_s caps;

  if (ioctl(fd, CEC_G_CAPS, (unsigned long)(uintptr_t)&caps) < 0)
    {
      fprintf(stderr, "CEC_G_CAPS failed: %d\n", errno);
      return EXIT_FAILURE;
    }

  printf("Logical addresses: up to %u\n", caps.max_logaddrs);
  printf("Monitor mode:      %s\n",
         (caps.flags & CEC_CAP_MONITOR) ? "yes" : "no");
  return EXIT_SUCCESS;
}

static int cec_cmd_addr(int fd, int argc, FAR char **argv)
{
  uint16_t logaddrs = 0;
  int i;

  if (argc == 0)
    {
      if (ioctl(fd, CEC_G_LOGADDRS,
                (unsigned long)(uintptr_t)&logaddrs) < 0)
        {
          fprintf(stderr, "CEC_G_LOGADDRS failed: %d\n", errno);
          return EXIT_FAILURE;
        }

      printf("Logical addresses:");
      for (i = 0; i < 15; i++)
        {
          if ((logaddrs & (1 << i)) != 0)
            {
              printf(" %d", i);
            }
        }

      printf("%s\n", logaddrs == 0 ? " none" : "");
      return EXIT_SUCCESS;
    }

  if (strcmp(argv[0], "none") != 0)
    {
      for (i = 0; i < argc; i++)
        {
          int la = cec_parse_la(argv[i], 14);

          if (la < 0)
            {
              return EXIT_FAILURE;
            }

          logaddrs |= 1 << la;
        }
    }

  if (ioctl(fd, CEC_S_LOGADDRS, (unsigned long)logaddrs) < 0)
    {
      fprintf(stderr, "CEC_S_LOGADDRS failed: %d\n", errno);
      return EXIT_FAILURE;
    }

  return EXIT_SUCCESS;
}

static int cec_cmd_poll(int fd, int la, bool verbose)
{
  struct cec_msg_s m;
  int ret;

  m.len = 1;
  m.msg[0] = CEC_MSG_HEADER(la, la);
  ret = cec_send(fd, &m);
  if (verbose)
    {
      printf("Address %d: %s\n", la,
             ret == 0 ? "in use (acknowledged)" :
             ret == -ENXIO ? "free (not acknowledged)" : strerror(-ret));
    }

  return ret;
}

static int cec_cmd_claim(int fd, int argc, FAR char **argv)
{
  int i;

  for (i = 0; i < argc; i++)
    {
      int la = cec_parse_la(argv[i], 14);
      int ret;

      if (la < 0)
        {
          return EXIT_FAILURE;
        }

      ret = cec_cmd_poll(fd, la, true);
      if (ret == -ENXIO)
        {
          if (ioctl(fd, CEC_S_LOGADDRS, (unsigned long)(1 << la)) < 0)
            {
              fprintf(stderr, "CEC_S_LOGADDRS failed: %d\n", errno);
              return EXIT_FAILURE;
            }

          printf("Claimed logical address %d\n", la);
          return EXIT_SUCCESS;
        }
      else if (ret != 0)
        {
          return EXIT_FAILURE;
        }
    }

  fprintf(stderr, "No free logical address\n");
  return EXIT_FAILURE;
}

static int cec_cmd_send(int fd, int argc, FAR char **argv)
{
  struct cec_msg_s m;
  int initiator = -1;
  int dest;
  int ret;
  int i;

  if (argc >= 2 && strcmp(argv[0], "-i") == 0)
    {
      initiator = cec_parse_la(argv[1], 15);
      if (initiator < 0)
        {
          return EXIT_FAILURE;
        }

      argc -= 2;
      argv += 2;
    }

  if (argc < 1 || argc > CEC_MAX_MSG_SIZE)
    {
      fprintf(stderr, "Missing destination or too many bytes\n");
      return EXIT_FAILURE;
    }

  dest = cec_parse_la(argv[0], 15);
  if (dest < 0)
    {
      return EXIT_FAILURE;
    }

  if (initiator < 0)
    {
      initiator = cec_first_la(fd);
    }

  m.len = argc;
  m.msg[0] = CEC_MSG_HEADER(initiator, dest);
  for (i = 1; i < argc; i++)
    {
      FAR char *end;
      unsigned long byte = strtoul(argv[i], &end, 16);

      if (*argv[i] == '\0' || *end != '\0' || byte > 0xff)
        {
          fprintf(stderr, "Invalid byte: %s\n", argv[i]);
          return EXIT_FAILURE;
        }

      m.msg[i] = byte;
    }

  cec_print("TX", &m);
  ret = cec_send(fd, &m);
  if (ret == 0)
    {
      printf("Acknowledged\n");
      return EXIT_SUCCESS;
    }

  printf("%s\n", ret == -ENXIO ? "Not acknowledged" : strerror(-ret));
  return EXIT_FAILURE;
}

static int cec_cmd_monitor(int fd, int argc, FAR char **argv)
{
  struct cec_msg_s m;
  bool all = false;
  long count = -1;

  if (argc > 0 && strcmp(argv[0], "-a") == 0)
    {
      all = true;
      argc--;
      argv++;
    }

  if (argc > 0)
    {
      count = strtol(argv[0], NULL, 0);
    }

  if (ioctl(fd, CEC_S_MONITOR, (unsigned long)all) < 0 && all)
    {
      fprintf(stderr, "CEC_S_MONITOR failed: %d\n", errno);
      return EXIT_FAILURE;
    }

  while (count != 0)
    {
      if (read(fd, &m, sizeof(m)) != sizeof(m))
        {
          fprintf(stderr, "read failed: %d\n", errno);
          break;
        }

      cec_print("RX", &m);
      if (count > 0)
        {
          count--;
        }
    }

  if (all)
    {
      ioctl(fd, CEC_S_MONITOR, 0ul);
    }

  return EXIT_SUCCESS;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR const char *devname = CONFIG_SYSTEM_CEC_DEVNAME;
  FAR const char *cmd;
  int ret = EXIT_FAILURE;
  int fd;
  int i = 1;

  if (argc > 2 && strcmp(argv[1], "-d") == 0)
    {
      devname = argv[2];
      i = 3;
    }

  if (i >= argc)
    {
      cec_usage(argv[0]);
      return EXIT_FAILURE;
    }

  cmd = argv[i++];
  fd = open(devname, O_RDWR);
  if (fd < 0)
    {
      fprintf(stderr, "Cannot open %s: %d\n", devname, errno);
      return EXIT_FAILURE;
    }

  if (strcmp(cmd, "caps") == 0)
    {
      ret = cec_cmd_caps(fd);
    }
  else if (strcmp(cmd, "addr") == 0)
    {
      ret = cec_cmd_addr(fd, argc - i, &argv[i]);
    }
  else if (strcmp(cmd, "claim") == 0 && i < argc)
    {
      ret = cec_cmd_claim(fd, argc - i, &argv[i]);
    }
  else if (strcmp(cmd, "poll") == 0 && i < argc)
    {
      int la = cec_parse_la(argv[i], 14);

      if (la >= 0)
        {
          ret = cec_cmd_poll(fd, la, true);
          ret = (ret == 0 || ret == -ENXIO) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
  else if (strcmp(cmd, "send") == 0)
    {
      ret = cec_cmd_send(fd, argc - i, &argv[i]);
    }
  else if (strcmp(cmd, "monitor") == 0)
    {
      ret = cec_cmd_monitor(fd, argc - i, &argv[i]);
    }
  else
    {
      cec_usage(argv[0]);
    }

  close(fd);
  return ret;
}
