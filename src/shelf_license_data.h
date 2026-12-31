#ifndef SHELF_LICENSE_DATA_H
#define SHELF_LICENSE_DATA_H

typedef struct {
    const char * id;
    const char * name;
    const char * license_short;
    const char * holder;
    const char * license_text;
    const char * readme_text;
    const char * github_url;
    const char * sponsor_url;
    const char * sponsor_label;
    const char * sponsor_url2;
    const char * sponsor_label2;
} shelf_license_entry_t;

extern const shelf_license_entry_t g_shelf_license_entries[];
extern const int g_shelf_license_entry_count;

#endif
