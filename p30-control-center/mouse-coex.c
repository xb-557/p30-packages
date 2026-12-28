/* SPDX-License-Identifier: GPL-2.0-only */
/* Request more radio time for WLAN on the P30's shared BT/WLAN controller. */
#include <bluetooth/bluetooth.h>
#include <bluetooth/hci.h>
#include <bluetooth/hci_lib.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    bdaddr_t peer;
    const unsigned char le_link = 0x80; /* Linux HCI LE_LINK */
    if (argc != 2 || str2ba(argv[1], &peer) < 0)
        return 2;

    int fd = hci_open_dev(0);
    if (fd < 0)
        return 3;

    struct hci_conn_info_req *req = calloc(1, sizeof(*req) + sizeof(struct hci_conn_info));
    if (!req) {
        close(fd);
        return 4;
    }
    bacpy(&req->bdaddr, &peer);
    req->type = le_link;
    int result = 5;
    if (ioctl(fd, HCIGETCONNINFO, req) == 0) {
        const struct hci_conn_info *link = req->conn_info;
        if (link->type == le_link && link->out && link->state == BT_CONNECTED &&
            !bacmp(&link->bdaddr, &peer)) {
            /* 12 x 1.25 ms, skip up to 44 events, 216 x 10 ms supervision. */
            result = hci_le_conn_update(fd, htobs(link->handle), htobs(12), htobs(12),
                                        htobs(44), htobs(216), 2500) < 0 ? 6 : 0;
        }
    }
    free(req);
    close(fd);
    return result;
}
