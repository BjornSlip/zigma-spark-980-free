"""Exercise the real CLI against a loopback fake agent; never touch native IPC."""
import copy,json,os,subprocess,tempfile,threading,unittest
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from pathlib import Path
EXE=os.environ.get('ZIGMACTL_TEST_BINARY',str(Path(__file__).resolve().parents[1]/'build/tests/zigmactl-cleanroom'))
class Cleanroom(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.tmp=tempfile.TemporaryDirectory();cls.token='test-room-password-123';cls.file=Path(cls.tmp.name)/'token';cls.file.write_text(cls.token+'\n')
  class Handler(BaseHTTPRequestHandler):
   def log_message(self,*a):pass
   def handle_request(self):
    n=int(self.headers.get('Content-Length','0'));body=json.loads(self.rfile.read(n)) if n else None
    cls.calls.append((self.command,self.path,body))
    assert self.headers['Authorization']=='Bearer '+cls.token
    assert self.headers['X-Zigma-Request']=='1'
    data=cls.doc if self.command=='GET' else ({'accepted':True} if cls.post_code==200 else {'error':'Rejected fixture'})
    raw=json.dumps(data).encode();self.send_response(200 if self.command=='GET' else cls.post_code);self.send_header('Content-Length',str(len(raw)+(1 if self.command=='POST' and cls.bad_length else 0)));self.end_headers();self.wfile.write(raw)
   do_GET=handle_request;do_POST=handle_request
  cls.server=ThreadingHTTPServer(('127.0.0.1',0),Handler);cls.thread=threading.Thread(target=cls.server.serve_forever,daemon=True);cls.thread.start()
 @classmethod
 def tearDownClass(cls):cls.server.shutdown();cls.thread.join();cls.server.server_close();cls.tmp.cleanup()
 def setUp(self):
  type(self).calls=[];type(self).post_code=200;type(self).bad_length=False;type(self).doc={'available':True,'editable':True,'power_available':True,'map_context':{'map_id':'16','room_signature':'current'},'rooms':[{'room_id':i,'label':['Cocina','Salón','Pasillo'][i],'clean_policy':{'noisy':'Normal'}} for i in range(3)]}
 def run_cli(self,*args,ok=0):
  env={**os.environ,'ZIGMA_AGENT_PORT':str(self.server.server_port),'ZIGMA_ACCESS_TOKEN_FILE':str(self.file)}
  p=subprocess.run([EXE,*args],env=env,capture_output=True,text=True,timeout=10);self.assertEqual(p.returncode,ok,p.stdout+p.stderr);self.assertNotIn(self.token,p.stdout+p.stderr);return p
 def posts(self):return [b for m,p,b in self.calls if m=='POST']
 def test_grouped_power_and_independent_defaults(self):
  self.run_cli('cleanroom','--room','0','--passes','2','--fan','3','--room','2')
  self.assertEqual(self.posts(),[{'action':'room_clean','map_context':self.doc['map_context'],'rooms':[{'room_id':0,'times':2,'fan_power':3},{'room_id':2,'times':1}]}])
 def test_all_repeat(self):
  self.run_cli('cleanroom','--all','--fan','2','--repeat-room','2')
  self.assertEqual(self.posts()[0]['rooms'],[{'room_id':i,'times':2 if i==2 else 1,'fan_power':2} for i in range(3)])
 def test_all_passes(self):
  self.run_cli('cleanroom','--passes','3','--all');self.assertTrue(all(r['times']==3 for r in self.posts()[0]['rooms']))
 def test_dry_read_only_and_names(self):
  p=self.run_cli('cleanroom','--room','0','--fan','3','--dry-run');self.assertIn('Cocina',p.stdout);self.assertIn('Dry run',p.stdout);self.assertEqual(self.posts(),[])
 def test_list_names_and_json(self):
  p=self.run_cli('rooms');self.assertIn('Cocina',p.stdout);self.assertIn('Salón',p.stdout)
  p=self.run_cli('rooms','--json');self.assertEqual(json.loads(p.stdout),self.doc);self.assertEqual(self.posts(),[])
 def test_unknown_room_or_repeat_refused(self):
  for args in [('cleanroom','--room','9'),('cleanroom','--all','--repeat-room','9')]:
   self.run_cli(*args,ok=2);self.assertEqual(self.posts(),[])
 def test_syntax_refused_before_network(self):
  for args in [[],['--room','0:1:3'],['--room','-1'],['--room','256'],['--room','0','--fan','4'],['--room','0','--passes','0'],['--room','0','--room','0'],['--all','--room','0'],['--room','1','--repeat-room','1'],['--all','--passes','3','--repeat-room','1'],['--fan','2','--room','0'],['--all','--repeat-room','1','--repeat-room','1']]:
   with self.subTest(args=args):self.run_cli('cleanroom',*args,ok=2);self.assertEqual(self.calls,[])
 def test_busy_or_unsupported_power(self):
  self.doc['editable']=False;self.run_cli('cleanroom','--room','0',ok=1);self.assertEqual(self.posts(),[])
  self.doc['editable']=True;self.doc['power_available']=False;self.run_cli('cleanroom','--room','0','--fan','2',ok=2);self.assertEqual(self.posts(),[])
 def test_all_limit_no_silent_truncation(self):
  self.doc['rooms']=[{'room_id':i} for i in range(17)];self.run_cli('cleanroom','--all',ok=2);self.assertEqual(self.posts(),[])
 def test_no_retry_after_refusal(self):
  type(self).post_code=500;self.run_cli('cleanroom','--room','0',ok=1);self.assertEqual(len(self.posts()),1)
 def test_truncated_accepted_reply_is_uncertain_not_retried(self):
  type(self).bad_length=True;p=self.run_cli('cleanroom','--room','0',ok=1);self.assertEqual(len(self.posts()),1);self.assertIn('uncertain',p.stderr)
 def test_help_without_agent(self):
  self.run_cli('cleanroom','--help');self.run_cli('--help');self.assertEqual(self.calls,[])
if __name__=='__main__':unittest.main()
