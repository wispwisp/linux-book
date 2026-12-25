/* The interface between plugin_host and its plugins. */
#ifndef PLUGIN_H
#define PLUGIN_H

/* Every plugin exports these two symbols. */
extern const char plugin_name[];
void plugin_run(const char *text);

/* The host exports this one for plugins (needs -rdynamic). */
void host_log(const char *msg);

#endif
