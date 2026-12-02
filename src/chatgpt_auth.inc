// Included from main.cpp after Geode and standard-library declarations.
// Session secrets remain in memory. Persist only the installation ID and the
// validated account's issued client ID/subject; never persist access tokens.
namespace sfxauth {
using J=matjson::Value;
using Fields=std::map<std::string,std::string>;
constexpr auto issuer="https://auth.openai.com";
constexpr auto resource="https://api.openai.com/v1";
constexpr auto scope="openid profile email offline_access resource.invoke chatgpt.tokens.use.direct";
constexpr auto permission="chatgpt.tokens.use.direct";
std::string subject,clientId,refreshToken,accountLabel;
bool connecting=false;
std::time_t expires=0;
std::string get(J const& j,std::string const& k){return j[k].asString().unwrapOr("");}
std::string enc(std::string const& s){
 static const char* hex="0123456789ABCDEF";std::string out;
 for(unsigned char c:s){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out+=char(c);else{out+='%';out+=hex[c>>4];out+=hex[c&15];}}return out;
}
std::string form(Fields const& f){std::string out;for(auto& [k,v]:f){if(!out.empty())out+='&';out+=enc(k)+"="+enc(v);}return out;}
std::string dec(std::string const& s){
 auto nib=[](char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;};
 std::string out;for(size_t i=0;i<s.size();++i){if(s[i]=='%'){if(i+2>=s.size())throw std::runtime_error("Invalid callback");int a=nib(s[i+1]),b=nib(s[i+2]);if(a<0||b<0)throw std::runtime_error("Invalid callback");out+=char(a*16+b);i+=2;}else out+=s[i]=='+'?' ':s[i];}return out;
}
Fields parseQuery(std::string const& s){
 Fields f;size_t p=0;while(p<s.size()){auto e=s.find('&',p);if(e==std::string::npos)e=s.size();auto eq=s.find('=',p);if(eq>=e)throw std::runtime_error("Invalid callback parameter");auto k=dec(s.substr(p,eq-p));if(!f.emplace(k,dec(s.substr(eq+1,e-eq-1))).second)throw std::runtime_error("Duplicate callback parameter");p=e+1;}return f;
}
std::string b64(unsigned char const* data,size_t n){
 const char* a="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";std::string s;unsigned v=0;int bits=0;for(size_t i=0;i<n;++i){v=(v<<8)|data[i];bits+=8;while(bits>=6){bits-=6;s+=a[(v>>bits)&63];}}if(bits)s+=a[(v<<(6-bits))&63];return s;
}
std::vector<unsigned char> un64(std::string const& s){
 std::vector<unsigned char> o;unsigned v=0;int bits=0;for(char c:s){int k=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='-'?62:c=='_'?63:-1;if(k<0)return {};v=(v<<6)|unsigned(k);bits+=6;if(bits>=8){bits-=8;o.push_back((v>>bits)&255);}}return o;
}
std::array<unsigned char,32> sha(std::string const& s){std::array<unsigned char,32> h{};if(mbedtls_sha256(reinterpret_cast<unsigned char const*>(s.data()),s.size(),h.data(),0)!=0)throw std::runtime_error("SHA256 failed");return h;}
std::vector<unsigned char> randomBytes(size_t n){
 std::vector<unsigned char> out(n);mbedtls_entropy_context e;mbedtls_ctr_drbg_context r;mbedtls_entropy_init(&e);mbedtls_ctr_drbg_init(&r);int code=mbedtls_ctr_drbg_seed(&r,mbedtls_entropy_func,&e,nullptr,0);
 if(!code)code=mbedtls_ctr_drbg_random(&r,out.data(),out.size());mbedtls_ctr_drbg_free(&r);mbedtls_entropy_free(&e);if(code)throw std::runtime_error("Secure random generator failed");return out;
}
std::string random64(){auto r=randomBytes(32);return b64(r.data(),r.size());}
std::filesystem::path recordPath(){return std::filesystem::path(Mod::get()->getSaveDir().string())/"chatgpt-registration.json";}
J readRecord(){std::ifstream f(recordPath());if(!f)return matjson::makeObject({});std::string s((std::istreambuf_iterator<char>(f)),{});auto j=matjson::parse(s);return j.isOk()?j.unwrap():matjson::makeObject({});}
void writeRecord(J const& j){
 auto p=recordPath(),tmp=p;tmp+=".tmp";std::filesystem::create_directories(p.parent_path());
 {std::ofstream f(tmp,std::ios::trunc);f<<j.dump();if(!f)throw std::runtime_error("Cannot save registration");}
 std::error_code ec;std::filesystem::rename(tmp,p,ec);if(ec){std::filesystem::remove(p,ec);ec.clear();std::filesystem::rename(tmp,p,ec);if(ec)throw std::runtime_error("Cannot save registration");}
}
std::string hostId(J& record){
 auto h=get(record,"host");if(h.starts_with("urn:uuid:")&&h.size()==45)return h;
 auto r=randomBytes(16);r[6]=(r[6]&15)|64;r[8]=(r[8]&63)|128;const char* hex="0123456789abcdef";h="urn:uuid:";for(size_t i=0;i<r.size();++i){if(i==4||i==6||i==8||i==10)h+='-';h+=hex[r[i]>>4];h+=hex[r[i]&15];}record["host"]=h;writeRecord(record);return h;
}
#ifdef _WIN32
using Sock=SOCKET;constexpr Sock bad=INVALID_SOCKET;
void closeSock(Sock s){if(s!=bad)closesocket(s);}
#else
using Sock=int;constexpr Sock bad=-1;
void closeSock(Sock s){if(s!=bad)close(s);}
#endif
struct Socket{Sock s=bad;~Socket(){closeSock(s);}Socket()=default;Socket(Socket const&)=delete;Socket& operator=(Socket const&)=delete;};
bool readable(Sock s,int ms){
 fd_set f;FD_ZERO(&f);FD_SET(s,&f);timeval tv{ms/1000,(ms%1000)*1000};
#ifdef _WIN32
 return select(0,&f,nullptr,nullptr,&tv)>0;
#else
 return select(s+1,&f,nullptr,nullptr,&tv)>0;
#endif
}
void reply(Sock s,bool ok){
 std::string body=ok?"Authorization received. Return to Geometry Dash.":"Invalid authorization callback. Return to Geometry Dash.";
 std::string msg="HTTP/1.1 "+std::string(ok?"200 OK":"400 Bad Request")+"\r\nContent-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
#ifdef _WIN32
 send(s,msg.data(),int(msg.size()),0);
#else
 send(s,msg.data(),msg.size(),MSG_NOSIGNAL);
#endif
}
struct Attempt {std::string state,nonce,verifier,redirect,client,expectedSubject,host;int gen=0;};
// Main-thread-only pending authorization, never written to disk or logs.
std::optional<Attempt> pending;
std::chrono::steady_clock::time_point pendingDeadline;
std::shared_ptr<std::atomic_bool> listenerStop;
void clearPending(){if(listenerStop)listenerStop->store(true);listenerStop.reset();pending.reset();}
void finish(std::string const& text){clearPending();connecting=false;notice(text);}
bool verifyId(std::string const& jwt,J const& keys,Attempt const& a,J& claims){
 auto x=jwt.find('.'),y=x==std::string::npos?x:jwt.find('.',x+1);if(x==std::string::npos||y==std::string::npos||jwt.find('.',y+1)!=std::string::npos)return false;
 auto hd=un64(jwt.substr(0,x)),pl=un64(jwt.substr(x+1,y-x-1)),sig=un64(jwt.substr(y+1));auto h=matjson::parse(std::string(hd.begin(),hd.end())),p=matjson::parse(std::string(pl.begin(),pl.end()));if(h.isErr()||p.isErr())return false;
 auto header=h.unwrap();claims=p.unwrap();if(get(header,"alg")!="RS256"||get(header,"kid").empty())return false;
 auto list=keys["keys"].asArray();if(list.isErr())return false;
 bool verified=false;auto digest=sha(jwt.substr(0,y));
 for(auto& k:list.unwrap()){
  if(get(k,"kid")!=get(header,"kid")||get(k,"kty")!="RSA")continue;
  auto n=un64(get(k,"n")),e=un64(get(k,"e"));if(n.size()<256||n.size()>1024||e.empty()||e.size()>8||sig.size()!=n.size())continue;
  mbedtls_rsa_context ctx;mbedtls_rsa_init(&ctx);int err=mbedtls_rsa_import_raw(&ctx,n.data(),n.size(),nullptr,0,nullptr,0,nullptr,0,e.data(),e.size());
  if(!err)err=mbedtls_rsa_complete(&ctx);if(!err)err=mbedtls_rsa_check_pubkey(&ctx);
  if(!err)err=mbedtls_rsa_pkcs1_verify(&ctx,MBEDTLS_MD_SHA256,32,digest.data(),sig.data());mbedtls_rsa_free(&ctx);if(!err){verified=true;break;}
 }
 if(!verified||get(claims,"iss")!=issuer||get(claims,"nonce")!=a.nonce||get(claims,"sub").empty())return false;
 auto exp=claims["exp"].asDouble();if(exp.isErr()||exp.unwrap()<=std::time(nullptr))return false;
 bool aud=get(claims,"aud")==a.client;
 auto ar=claims["aud"].asArray();if(ar.isOk()){auto arr=ar.unwrap();aud=arr.size()==1&&arr[0].asString().unwrapOr("")==a.client;}
 if(!aud||(!a.expectedSubject.empty()&&get(claims,"sub")!=a.expectedSubject))return false;
 return true;
}
void discover(std::string token,int gen){
 auto req=utils::web::WebRequest();req.header("Authorization","Bearer "+token).followRedirects(false);
 async::spawn(req.get("https://api.openai.com/v1/models"),[token=std::move(token),gen](utils::web::WebResponse resp) mutable{
  if(gen!=aiGeneration)return;
  if(resp.code()!=200){finish(fmt::format("ChatGPT model discovery failed (HTTP {}). Check plan eligibility.",resp.code()));return;}
  auto j=resp.json();if(j.isErr()){finish("Invalid model catalog.");return;}auto list=j.unwrap()["models"].asArray();if(list.isErr()){finish("No authorized model catalog.");return;}
  std::string chosen;for(auto& item:list.unwrap()){auto slug=get(item,"slug");if(get(item,"visibility")=="list"&&slug.starts_with("gpt-")&&!slug.contains("codex")){chosen=slug;break;}}
  if(chosen.empty()){finish("No compatible model available for this ChatGPT plan.");return;}
  aiToken=std::move(token);aiModel=chosen;finish("ChatGPT connected: "+accountLabel+"\nUsing ChatGPT plan for up to 3 numeric optimization requests per ordinary import.");
 });
}
void exchange(Attempt a,std::string code){
 auto req=utils::web::WebRequest();req.header("Content-Type","application/x-www-form-urlencoded").followRedirects(false).bodyString(form({{"grant_type","authorization_code"},{"client_id",a.client},{"code",code},{"code_verifier",a.verifier},{"redirect_uri",a.redirect},{"resource",resource}}));
 async::spawn(req.post("https://auth.openai.com/api/accounts/oauth/token"),[a](utils::web::WebResponse r){
  if(a.gen!=aiGeneration)return;
  if(r.code()!=200){finish(fmt::format("Authorization exchange failed (HTTP {}). Sign in again.",r.code()));return;}
  auto data=r.json();if(data.isErr()){finish("Invalid authorization response.");return;}auto tokens=data.unwrap();
  auto access=get(tokens,"access_token"),id=get(tokens,"id_token");
  if(access.empty()||id.empty()){finish("Missing verified credentials.");return;}
  auto request=utils::web::WebRequest();request.followRedirects(false);
  async::spawn(request.get("https://auth.openai.com/.well-known/openid-configuration"),[a,tokens](utils::web::WebResponse discovery){
   if(a.gen!=aiGeneration)return;
   auto d=discovery.json();if(discovery.code()!=200||d.isErr()){finish("Identity discovery failed.");return;}auto cfg=d.unwrap();auto jwks=get(cfg,"jwks_uri");
   if(get(cfg,"issuer")!=issuer||!jwks.starts_with("https://auth.openai.com/")){finish("Unexpected identity provider.");return;}
   auto req=utils::web::WebRequest();req.followRedirects(false);
   async::spawn(req.get(jwks),[a,tokens](utils::web::WebResponse keys){
    if(a.gen!=aiGeneration)return;
    try{
     auto k=keys.json();J claims;if(keys.code()!=200||k.isErr()||!verifyId(get(tokens,"id_token"),k.unwrap(),a,claims)){finish("ChatGPT identity verification failed.");return;}
     auto record=readRecord();record["host"]=a.host;record["client"]=a.client;record["subject"]=get(claims,"sub");writeRecord(record);
     auto granted=" "+get(tokens,"scope")+" ";if(granted.find(std::string(" ")+permission+" ")==std::string::npos){finish("Signed in, but ChatGPT plan permission was not granted.");return;}
     auto duration=tokens["expires_in"].asDouble();if(duration.isErr()||duration.unwrap()<=0||duration.unwrap()>864000){finish("Invalid credential lifetime.");return;}
     subject=get(claims,"sub");clientId=a.client;refreshToken=get(tokens,"refresh_token");accountLabel=get(claims,"email");if(accountLabel.empty())accountLabel="authorized account";
     expires=std::time(nullptr)+std::time_t(duration.unwrap());discover(get(tokens,"access_token"),a.gen);
    }catch(...){finish("Could not verify or store ChatGPT registration.");}
   });
  });
 });
}
// A failed local redirect can be completed using the exact same callback URL
// in the running process. No session token is requested; the authorization
// code is single-use, bound to the original PKCE verifier and state.
bool validCallback(Attempt& a,Fields const& f,std::string& code){
 auto field=[&](std::string const& k){auto it=f.find(k);return it==f.end()?std::string{}:it->second;};
 if(field("state")!=a.state||!field("error").empty())return false;
 auto issued=field("client_id");
 if(a.client=="dynamic_agent_client"){
  if(issued.empty()||issued=="dynamic_agent_client")return false;
  a.client=issued;
 }else if(!issued.empty()&&issued!=a.client)return false;
 code=field("code");return !code.empty()&&code.size()<=8192;
}
void completePending(Fields const& fields){
 if(!pending||std::chrono::steady_clock::now()>=pendingDeadline){finish("Authorization expired. Start a new sign-in.");return;}
 Attempt a=*pending;std::string code;
 if(!validCallback(a,fields,code)){notice("Invalid callback or authorization not granted. Use the complete address from this sign-in.");return;}
 clearPending();exchange(a,code);
}
void pasteCallback(){
 if(!pending){notice("No pending browser sign-in. Start a new sign-in first.");return;}
 auto url=utils::clipboard::read();
 while(!url.empty()&&(url.back()=='\r'||url.back()=='\n'||url.back()==' '))url.pop_back();
 auto prefix=pending->redirect+"?";
 if(url.size()>16384||!url.starts_with(prefix)){notice("Copy the FULL address from the browser's address bar, starting with "+prefix);return;}
 try{
  auto fields=parseQuery(url.substr(prefix.size()));
  utils::clipboard::write("");
  completePending(fields);
 }catch(...){notice("Invalid callback address. Copy the full browser URL.");}
}
void pendingPopup(){
 if(!pending){notice("Connecting. Complete sign-in in the browser.");return;}
 if(std::chrono::steady_clock::now()>=pendingDeadline){finish("Authorization expired. Start again.");return;}
 createQuickPopup("Finish ChatGPT sign-in","If the browser says it cannot connect to 127.0.0.1, copy the COMPLETE address from the browser address bar. Return here and choose Paste callback. Do not send this URL to anyone. Keep Geometry Dash open.","Cancel sign-in","Paste callback",[](auto*,bool ok){
  if(ok)pasteCallback();else{++aiGeneration;finish("Sign-in cancelled.");}
 });
}
void begin(bool fresh){
 if(connecting||busy)return;connecting=true;int gen=++aiGeneration;clearPending();auto stop=std::make_shared<std::atomic_bool>(false);listenerStop=stop;
 try{
  auto record=readRecord();Attempt a;a.gen=gen;a.host=hostId(record);a.state=random64();a.nonce=random64();a.verifier=random64();
  a.client=fresh?"":get(record,"client");a.expectedSubject=fresh?"":get(record,"subject");
  if(a.client.empty())a.client="dynamic_agent_client";
  std::thread([a,stop]() mutable {
   try{
#ifdef _WIN32
    WSADATA ws{};if(WSAStartup(MAKEWORD(2,2),&ws)!=0)throw std::runtime_error("Socket startup failed");struct Cleanup{~Cleanup(){WSACleanup();}} cleanup;
#endif
    Socket listener;listener.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener.s==bad)throw std::runtime_error("Cannot open local callback");
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=0;
    if(bind(listener.s,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))!=0||listen(listener.s,4)!=0)throw std::runtime_error("Cannot bind local callback");
#ifdef _WIN32
    int len=sizeof(addr);
#else
    socklen_t len=sizeof(addr);
#endif
    if(getsockname(listener.s,reinterpret_cast<sockaddr*>(&addr),&len)!=0)throw std::runtime_error("Cannot read callback port");
    a.redirect="http://127.0.0.1:"+std::to_string(ntohs(addr.sin_port))+"/auth/callback";auto digest=sha(a.verifier);
    Fields params{{"client_id",a.client},{"ext_agent_host_id",a.host},{"response_type","code"},{"redirect_uri",a.redirect},{"scope",scope},{"resource",resource},{"state",a.state},{"nonce",a.nonce},{"code_challenge_method","S256"},{"code_challenge",b64(digest.data(),digest.size())},{"prompt","consent"}};
    if(a.client=="dynamic_agent_client")params["agent_name_hint"]="SFX Rebuilder";
    auto url=std::string(issuer)+"/api/accounts/authorize?"+form(params);
    auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(15);
    geode::queueInMainThread([a,url,deadline]{if(a.gen!=aiGeneration)return;pending=a;pendingDeadline=deadline;utils::web::openLinkInBrowser(url);});
    while(!stop->load()&&std::chrono::steady_clock::now()<deadline){
     if(!readable(listener.s,500))continue;Socket peer;peer.s=accept(listener.s,nullptr,nullptr);if(peer.s==bad)continue;
     std::string req;char buf[2048];for(int i=0;i<8&&req.find("\r\n\r\n")==std::string::npos&&req.size()<16384;++i){if(!readable(peer.s,1000))break;int got=recv(peer.s,buf,sizeof(buf),0);if(got<=0)break;req.append(buf,got);}
     const std::string prefix="GET /auth/callback?";if(!req.starts_with(prefix)){reply(peer.s,false);continue;}auto end=req.find(' ',prefix.size());if(end==std::string::npos){reply(peer.s,false);continue;}
     Fields f;try{f=parseQuery(req.substr(prefix.size(),end-prefix.size()));}catch(...){reply(peer.s,false);continue;}
     Attempt checked=a;std::string code;
     if(!validCallback(checked,f,code)){reply(peer.s,false);continue;}
     reply(peer.s,true);geode::queueInMainThread([gen=a.gen,f=std::move(f)]{if(gen==aiGeneration&&pending)completePending(f);});return;
    }
    if(stop->load())return;
    geode::queueInMainThread([gen=a.gen]{if(gen==aiGeneration&&pending)finish("ChatGPT authorization expired. Try again.");});
   }catch(std::exception const&){geode::queueInMainThread([gen=a.gen]{if(gen!=aiGeneration)return;if(pending)notice("Local callback unavailable. Use Connect ChatGPT > Paste callback.");else finish("Could not start the local callback listener.");});}
  }).detach();
 }catch(...){finish("Could not prepare secure ChatGPT authorization.");}
}
void disconnect(){
 ++aiGeneration;clearPending();aiToken.clear();aiModel.clear();expires=0;connecting=false;
 auto token=std::move(refreshToken);auto client=clientId;refreshToken.clear();accountLabel.clear();
 if(token.empty()){notice("Disconnected locally. Manage access in ChatGPT settings.");return;}
 auto req=utils::web::WebRequest();req.followRedirects(false);
 async::spawn(req.get("https://auth.openai.com/.well-known/openid-configuration"),[token,client](utils::web::WebResponse r){
  auto d=r.json();auto url=d.isOk()?get(d.unwrap(),"revocation_endpoint"):"";
  if(r.code()!=200||!url.starts_with("https://auth.openai.com/")){notice("Signed out locally; remote revocation not confirmed.");return;}
  auto request=utils::web::WebRequest();request.header("Content-Type","application/x-www-form-urlencoded").followRedirects(false).bodyString(form({{"token",token},{"token_type_hint","refresh_token"},{"client_id",client}}));
  async::spawn(request.post(url),[](utils::web::WebResponse r){notice(r.code()==200?"ChatGPT disconnected.":"Signed out locally; remote revocation not confirmed.");});
 });
}
}
void configureAI(){
 using namespace sfxauth;
 if(busy){notice("Wait until the current import finishes.");return;}
 if(connecting){pendingPopup();return;}
 if(!aiToken.empty()&&expires>std::time(nullptr)+60){
  createQuickPopup("Using ChatGPT plan","Connected account: "+accountLabel+"\nOnly numerical audio diagnostics are sent. No original audio is uploaded.","Manage usage","Disconnect",[](auto*,bool ok){if(ok)sfxauth::disconnect();else utils::web::openLinkInBrowser("https://chatgpt.com/#settings/Usage");});return;
 }
 aiToken.clear();aiModel.clear();
 createQuickPopup("Continue with ChatGPT","Authorize SFX Rebuilder in your browser. Eligible ChatGPT plans can power up to three numeric DSP optimization attempts per import. No API key or browser token needed. If the browser cannot reach 127.0.0.1, copy its full address, return to the game, and press Connect ChatGPT again.","Cancel","Continue with ChatGPT",[](auto*,bool ok){if(ok)sfxauth::begin(false);});
}
