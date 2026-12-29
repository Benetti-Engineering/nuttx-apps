/****************************************************************************
 * apps/examples/typec/typec_main.c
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

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/usb/typec.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* PD message header */

#define PD_HDR_TYPE(h)        ((h) & 0x1f)
#define PD_HDR_REV(h)         (((h) >> 6) & 3)
#define PD_HDR_ID(h)          (((h) >> 9) & 7)
#define PD_HDR_NDO(h)         (((h) >> 12) & 7)
#define PD_HDR_EXTENDED       (1 << 15)

#define PD_DATA_SRC_CAP       1
#define PD_DATA_REQUEST       2
#define PD_DATA_VDM           15

/* Requested current, at most 500 mA (in 10 mA units) */

#define REQUEST_MAX_CURRENT   50

#define NELEM(a)              (sizeof(a) / sizeof((a)[0]))

/****************************************************************************
 * Private Data
 ****************************************************************************/

static FAR const char *g_ctrlname[] =
{
  NULL, "GoodCRC", "GotoMin", "Accept", "Reject", "Ping", "PS_RDY",
  "Get_Source_Cap", "Get_Sink_Cap", "DR_Swap", "PR_Swap", "VCONN_Swap",
  "Wait", "Soft_Reset", NULL, NULL, "Not_Supported",
  "Get_Source_Cap_Extended", "Get_Status", "FR_Swap", "Get_PPS_Status",
  "Get_Country_Codes", "Get_Sink_Cap_Extended"
};

static FAR const char *g_dataname[] =
{
  NULL, "Source_Capabilities", "Request", "BIST", "Sink_Capabilities",
  "Battery_Status", "Alert", "Get_Country_Info", "Enter_USB"
};

static FAR const char *g_ccname[] =
{
  "open", "Ra", "Rd", "Rp-default", "Rp-1.5A", "Rp-3.0A"
};

static FAR const char *g_rpname[] =
{
  "none", "default", "1.5A", "3.0A"
};

static FAR const char *g_sopname[] =
{
  "SOP", "SOP'", "SOP''", "SOP'_Debug", "SOP''_Debug", "Hard_Reset",
  "Cable_Reset"
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint32_t pd_object(FAR const struct typec_pdmsg_s *msg, int i)
{
  FAR const uint8_t *p = &msg->data[2 + 4 * i];

  return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void print_status(int fd)
{
  struct typec_status_s st;

  if (ioctl(fd, TYPECIOC_GETSTATUS, (unsigned long)&st) < 0)
    {
      printf("TYPECIOC_GETSTATUS failed: %d\n", errno);
      return;
    }

  printf("%s: CC1 %s, CC2 %s",
         st.attached ? "attached" : "detached",
         st.cc1 < NELEM(g_ccname) ? g_ccname[st.cc1] : "?",
         st.cc2 < NELEM(g_ccname) ? g_ccname[st.cc2] : "?");

  if (st.attached)
    {
      printf(", orientation CC%d, Rp %s", st.polarity,
             st.rp < NELEM(g_rpname) ? g_rpname[st.rp] : "?");
    }

  if (st.rxdropped > 0)
    {
      printf(", %u messages dropped", st.rxdropped);
    }

  printf("\n");
}

static void print_pdos(FAR const struct typec_pdmsg_s *msg, int ndo)
{
  int i;

  for (i = 0; i < ndo; i++)
    {
      uint32_t pdo = pd_object(msg, i);
      unsigned long v1 = ((pdo >> 10) & 0x3ff) * 50;
      unsigned long v2 = ((pdo >> 20) & 0x3ff) * 50;

      switch (pdo >> 30)
        {
          case 0:
            printf("  PDO%d fixed %lu mV, %lu mA\n", i + 1, v1,
                   (unsigned long)(pdo & 0x3ff) * 10);
            break;

          case 1:
            printf("  PDO%d battery %lu-%lu mV, %lu mW\n", i + 1, v1, v2,
                   (unsigned long)(pdo & 0x3ff) * 250);
            break;

          case 2:
            printf("  PDO%d variable %lu-%lu mV, %lu mA\n", i + 1, v1, v2,
                   (unsigned long)(pdo & 0x3ff) * 10);
            break;

          default:
            printf("  PDO%d augmented %08lx\n", i + 1, (unsigned long)pdo);
            break;
        }
    }
}

static void print_msg(FAR const struct typec_pdmsg_s *msg)
{
  FAR const char *name = NULL;
  uint16_t hdr;
  int type;
  int ndo;
  int i;

  if (msg->sop >= NELEM(g_sopname))
    {
      printf("Unknown record %d\n", msg->sop);
      return;
    }

  if (msg->sop >= TYPEC_SOP_HARD_RESET)
    {
      printf("%s\n", g_sopname[msg->sop]);
      return;
    }

  hdr  = msg->data[0] | (msg->data[1] << 8);
  type = PD_HDR_TYPE(hdr);
  ndo  = PD_HDR_NDO(hdr);

  if ((hdr & PD_HDR_EXTENDED) == 0)
    {
      if (ndo == 0 && type < NELEM(g_ctrlname))
        {
          name = g_ctrlname[type];
        }
      else if (ndo > 0 && type < NELEM(g_dataname))
        {
          name = g_dataname[type];
        }
      else if (ndo > 0 && type == PD_DATA_VDM)
        {
          name = "Vendor_Defined";
        }
    }

  printf("%s %s%s (type %d) id %d rev %d.0:", g_sopname[msg->sop],
         (hdr & PD_HDR_EXTENDED) != 0 ? "extended " : "",
         name != NULL ? name : "message", type, PD_HDR_ID(hdr),
         PD_HDR_REV(hdr) + 1);

  for (i = 0; i < msg->len; i++)
    {
      printf(" %02x", msg->data[i]);
    }

  printf("\n");

  if ((hdr & PD_HDR_EXTENDED) == 0 && type == PD_DATA_SRC_CAP &&
      ndo > 0 && msg->len >= 2 + 4 * ndo)
    {
      print_pdos(msg, ndo);
    }
}

static bool is_srccap(FAR const struct typec_pdmsg_s *msg)
{
  uint16_t hdr = msg->data[0] | (msg->data[1] << 8);

  return msg->sop == TYPEC_SOP && msg->len >= 6 &&
         (hdr & PD_HDR_EXTENDED) == 0 && PD_HDR_NDO(hdr) > 0 &&
         PD_HDR_TYPE(hdr) == PD_DATA_SRC_CAP;
}

/* Request the first PDO (the vSafe5V fixed supply) of a
 * Source_Capabilities.  Returns the requested current in 10 mA units.
 */

static int send_request(int fd, FAR const struct typec_pdmsg_s *caps,
                        FAR uint8_t *msgid)
{
  struct typec_pdmsg_s req;
  uint16_t caphdr = caps->data[0] | (caps->data[1] << 8);
  uint32_t current = pd_object(caps, 0) & 0x3ff;
  uint32_t rdo;
  uint16_t hdr;

  if (current > REQUEST_MAX_CURRENT)
    {
      current = REQUEST_MAX_CURRENT;
    }

  /* Object position 1, USB communications capable, no USB suspend,
   * operating and maximum current.
   */

  rdo = (1u << 28) | (1u << 25) | (1u << 24) | (current << 10) | current;

  /* Request with one data object, from a sink UFP, at the revision of
   * the source.
   */

  hdr = PD_DATA_REQUEST | (caphdr & (3 << 6)) | ((*msgid & 7) << 9) |
        (1 << 12);

  req.sop     = TYPEC_SOP;
  req.len     = 6;
  req.data[0] = hdr & 0xff;
  req.data[1] = hdr >> 8;
  req.data[2] = rdo & 0xff;
  req.data[3] = (rdo >> 8) & 0xff;
  req.data[4] = (rdo >> 16) & 0xff;
  req.data[5] = rdo >> 24;

  if (ioctl(fd, TYPECIOC_SENDMSG, (unsigned long)&req) < 0)
    {
      return -errno;
    }

  *msgid = (*msgid + 1) & 7;
  return (int)current;
}

static void show_usage(FAR const char *progname)
{
  fprintf(stderr, "Usage: %s [-d <dev>] [-r] [-t <seconds>]\n", progname);
  fprintf(stderr, "  -d  device (default /dev/typec0)\n");
  fprintf(stderr, "  -r  request the first PDO (5 V) of the source\n");
  fprintf(stderr, "  -t  run time in seconds, 0: no limit (default 60)\n");
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR const char *devpath = "/dev/typec0";
  struct typec_pdmsg_s msg;
  struct pollfd pfd;
  uint8_t msgid = 0;
  bool request = false;
  long runtime = 60;
  time_t start;
  int ret;
  int opt;
  int fd;

  while ((opt = getopt(argc, argv, "d:rt:h")) != -1)
    {
      switch (opt)
        {
          case 'd':
            devpath = optarg;
            break;

          case 'r':
            request = true;
            break;

          case 't':
            runtime = strtol(optarg, NULL, 0);
            break;

          default:
            show_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

  fd = open(devpath, O_RDONLY | O_NONBLOCK);
  if (fd < 0)
    {
      printf("Cannot open %s: %d\n", devpath, errno);
      return EXIT_FAILURE;
    }

  print_status(fd);
  start = time(NULL);

  for (; ; )
    {
      pfd.fd      = fd;
      pfd.events  = POLLIN | POLLPRI;
      pfd.revents = 0;

      ret = poll(&pfd, 1, 1000);
      if (ret < 0 && errno != EINTR)
        {
          printf("poll failed: %d\n", errno);
          break;
        }

      if ((pfd.revents & POLLPRI) != 0)
        {
          print_status(fd);
        }

      while ((pfd.revents & POLLIN) != 0 &&
             read(fd, &msg, sizeof(msg)) == sizeof(msg))
        {
          /* Answer first: the source waits for the Request for at most
           * tSenderResponse (24 to 30 ms), less than printing takes.
           */

          if (request && is_srccap(&msg))
            {
              ret = send_request(fd, &msg, &msgid);
              print_msg(&msg);
              if (ret < 0)
                {
                  printf("Request failed: %d\n", ret);
                }
              else
                {
                  printf("Sent Request for PDO1, %d mA\n", ret * 10);
                }

              continue;
            }

          if (msg.sop == TYPEC_SOP_HARD_RESET)
            {
              msgid = 0;
            }

          print_msg(&msg);
        }

      if (runtime > 0 && time(NULL) - start >= runtime)
        {
          break;
        }
    }

  close(fd);
  return EXIT_SUCCESS;
}
