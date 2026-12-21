/*
 * Copyright (C) 2026 The pgagroal community
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list
 * of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this
 * list of conditions and the following disclaimer in the documentation and/or other
 * materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may
 * be used to endorse or promote products derived from this software without specific
 * prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
 * THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
 * OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
 * TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include <pgagroal.h>
#include <tsclient.h>
#include <mctf.h>
#include <network.h>
#include <shmem.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

static int listen_unix_socket(const char* path);

// simple
MCTF_TEST(test_pgagroal_connection)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, database, true, 0, 0, 0);
   MCTF_ASSERT(found, cleanup, "success status not found");
cleanup:
   MCTF_FINISH();
}

// baseline
MCTF_TEST(test_pgagroal_connection_load)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, database, true, 6, 0, 1000);
   MCTF_ASSERT(found, cleanup, "success status not found");
cleanup:
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_bind_unix_socket_no_fd_leak_on_error)
{
   int fd = -1;
   int fd_before = -1;
   int fd_after = -1;
   void* saved_shmem = shmem;

   fd_before = open("/dev/null", O_RDONLY);
   MCTF_ASSERT(fd_before >= 0, cleanup, "failed to open /dev/null before");
   close(fd_before);

   MCTF_ASSERT(pgagroal_bind_unix_socket("/nonexistent_pgagroal_parent_dir_xyz/sockdir", "pgagroal", &fd) != 0,
               cleanup, "binding in nonexistent parent dir must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must be reset to -1 on failure");

   fd_after = open("/dev/null", O_RDONLY);
   MCTF_ASSERT(fd_after >= 0, cleanup, "failed to open /dev/null after");
   close(fd_after);
   MCTF_ASSERT_INT_EQ(fd_after, fd_before, cleanup, "socket fd leaked on error");

   MCTF_ASSERT(pgagroal_bind_unix_socket("/tmp", "pgagroal", NULL) != 0,
               cleanup, "NULL fd pointer must fail");

   MCTF_ASSERT(pgagroal_bind_unix_socket("/tmp", NULL, &fd) != 0,
               cleanup, "NULL file pointer must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must remain -1 on NULL file");

   shmem = NULL;
   MCTF_ASSERT(pgagroal_bind_unix_socket("/tmp", "pgagroal", &fd) != 0,
               cleanup, "NULL shmem/config must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must remain -1 on NULL shmem");
   shmem = saved_shmem;

cleanup:
   shmem = saved_shmem;
   if (fd >= 0)
   {
      close(fd);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_connect_unix_socket_paths)
{
   /* A server socket is named after the port of the server, while the sockets
    * of pgagroal itself are named after the port of pgagroal. */
   char directory[] = "/tmp/pgagroal_uds_XXXXXX";
   char server_path[MISC_LENGTH] = {0};
   char own_path[MISC_LENGTH] = {0};
   char* created = NULL;
   int server_listen = -1;
   int own_listen = -1;
   int fd = -1;
   void* saved_shmem = shmem;
   struct main_configuration* config = NULL;

   config = calloc(1, sizeof(struct main_configuration));
   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "failed to allocate the configuration");
   config->common.port = 2345;
   shmem = config;

   created = mkdtemp(directory);
   MCTF_ASSERT_PTR_NONNULL(created, cleanup, "failed to create the socket directory");
   snprintf(server_path, sizeof(server_path), "%s/.s.PGSQL.5432", directory);
   snprintf(own_path, sizeof(own_path), "%s/%s.2345", directory, MAIN_UDS);

   server_listen = listen_unix_socket(server_path);
   MCTF_ASSERT(server_listen >= 0, cleanup, "failed to listen on the server socket");
   MCTF_ASSERT_INT_EQ(pgagroal_connect_server_unix_socket(directory, 5432, &fd), 0, cleanup,
                      "the server socket must be reached at .s.PGSQL.5432");
   close(fd);
   fd = -1;

   own_listen = listen_unix_socket(own_path);
   MCTF_ASSERT(own_listen >= 0, cleanup, "failed to listen on the pgagroal socket");
   MCTF_ASSERT_INT_EQ(pgagroal_connect_unix_socket(directory, MAIN_UDS, &fd), 0, cleanup,
                      "the pgagroal socket must be reached with the pgagroal port appended");
   close(fd);
   fd = -1;

   MCTF_ASSERT(pgagroal_connect_server_unix_socket(directory, 5433, &fd) != 0, cleanup,
               "connecting to a missing server socket must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must be reset to -1 on failure");

cleanup:
   shmem = saved_shmem;
   if (fd >= 0)
   {
      close(fd);
   }
   if (server_listen >= 0)
   {
      close(server_listen);
      unlink(server_path);
   }
   if (own_listen >= 0)
   {
      close(own_listen);
      unlink(own_path);
   }
   if (created != NULL)
   {
      rmdir(directory);
   }
   free(config);
   MCTF_FINISH();
}

static int
listen_unix_socket(const char* path)
{
   int fd = -1;
   struct sockaddr_un addr;

   fd = socket(AF_UNIX, SOCK_STREAM, 0);
   if (fd < 0)
   {
      return -1;
   }

   memset(&addr, 0, sizeof(addr));
   addr.sun_family = AF_UNIX;
   strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

   if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0 || listen(fd, 1) != 0)
   {
      close(fd);
      return -1;
   }

   return fd;
}
