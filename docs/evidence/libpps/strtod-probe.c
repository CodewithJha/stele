#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <float.h>
int main(void){
 const char *s[]={"-463746.44009272818","-463746.4400927281","0.1","0.30000000000000004","5e-324","1.7976931348623157e308","362648.67069302098","123456789.123456789","1e300","-1e-300","2.2250738585072014e-308"};
 for(unsigned i=0;i<sizeof s/sizeof*s;i++){ double d=strtod(s[i],NULL); uint64_t b; memcpy(&b,&d,8); printf("%-26s -> %016llx %.17g\n",s[i],(unsigned long long)b,d);}
 double v[]={0.1,1.0/3.0,1e300,-1e-300,123456789.123456789,DBL_MIN,DBL_MAX,5e-324,100.0,-0.5};
 for(unsigned i=0;i<sizeof v/sizeof*v;i++){ char t[64]; int ok=0; for(int p=15;p<=17;p++){snprintf(t,sizeof t,"%.*g",p,v[i]); if(strtod(t,NULL)==v[i]){ok=1;break;}} printf("enc_007 val %u text %s roundtrip=%d\n",i,t,ok);}
 return 0;}
