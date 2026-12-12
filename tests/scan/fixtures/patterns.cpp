#include <fcntl.h>
#include <unistd.h>
#include <pps.h>
#include <pps_decoder.h>
#include <pps_encoder.h>

void pps_patterns(void)
{
    int publisher = open("/pps/media/status?nopersist", O_RDWR | O_CREAT, 0666);
    int subscriber = open("/pps/media/.all?wait,delta", O_RDONLY | O_NONBLOCK);
    int filtered = open("/pps/media/status?f=volume>=10+muted", O_RDONLY);
    int server = open("/pps/rpc/control?server,flow=64,hiwater=80,cred", O_RDWR);
    int odd = open("/pps/media/status?flags=1", O_RDONLY);
    int tuning = open("/pps/media/status?verbose=2,reflect,backlog=32,crypt=domain", O_RDONLY);
    int listing = open("/pps/media/.all", O_RDONLY);
    int command = PPS_CMD_RECOVER;
    (void)publisher; (void)subscriber; (void)filtered; (void)server; (void)odd;
    (void)tuning; (void)listing; (void)command;
    write(publisher, "title::example\nvolume:n:10\nmuted:b:false\n", 40);
    write(publisher, "[n]temporary::yes\n[-n]persistent::no\n[i]genres::rock,\n", 60);
    write(publisher, "[n]@status\n", 10);
    write(publisher, "-volume\n", 8);
    write(publisher, "@status\n", 8);
    unlink("/pps/media/old");
    pps_decoder_t *decoder = 0;
    pps_encoder_t *encoder = 0;
    (void)decoder; (void)encoder;
}
