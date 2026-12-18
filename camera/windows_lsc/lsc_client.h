#include "lsc_protocol.h"
int talkman_lsc_query(const struct lsc_request *,struct lsc_reply *);
int talkman_lsc_query_sensor(unsigned,const struct lsc_request *,struct lsc_reply *);
int talkman_lsc_temporal_query(unsigned,const struct lsc_temporal_request *,struct lsc_reply *,int);
int talkman_lsc_metadata_query(unsigned,const struct lsc_request *,struct lsc_reply *);
int talkman_linear_query(unsigned,const struct linear_request *,struct linear_reply *);
int talkman_color_query(unsigned,const struct color_request *,struct color_reply *);

int talkman_srgb_query(unsigned, const struct color_original_request *, struct color_srgb_reply *);
int talkman_original_color_query(unsigned,const struct color_original_request *,struct color_reply *);
