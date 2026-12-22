#include "shelf_notify.h"

#include <stdio.h>
#include <string.h>

int main(void)
{
    shelf_notify_clear_all();
    bool ok1 = shelf_notify_post("notes", "saved", "笔记已保存", "本地笔记已保存到存储卡", 0);
    bool ok2 = shelf_notify_post("calculator", NULL, "计算完成", "12 + 3 = 15", 1);
    if (!ok1 || !ok2) {
        fprintf(stderr, "post failed\n");
        return 1;
    }

    shelf_notification_t list[8];
    int n = shelf_notify_list(list, 8);
    printf("count=%d\n", n);
    for (int i = 0; i < n; i++)
        printf("  %s app=%s title=%s body=%s prio=%d ts=%llu\n",
               list[i].file, list[i].app_id, list[i].title, list[i].body,
               list[i].priority, (unsigned long long) list[i].timestamp);
    if (n != 2) return 2;
    if (strcmp(list[0].app_id, "calculator") != 0) return 3;
    if (!shelf_notify_cancel("notes", "saved")) return 4;
    n = shelf_notify_list(list, 8);
    printf("after cancel count=%d\n", n);
    if (n != 1) return 5;
    if (!shelf_notify_cancel_all("calculator")) return 6;
    n = shelf_notify_list(list, 8);
    printf("after cancel_all count=%d\n", n);
    if (n != 0) return 7;
    return 0;
}
