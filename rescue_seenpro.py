#!/usr/bin/env python3
"""One-time, sequential SeenPro business-data rescue."""
from __future__ import annotations

import calendar, hashlib, json, os, pickle, random, re, sys, time, unicodedata
from datetime import date, datetime, timedelta
from pathlib import Path
from urllib.parse import parse_qs, urljoin, urlparse

sys.path.insert(0, str(Path(__file__).resolve().parent / ".rescue_deps"))
if hasattr(sys.stdout,"reconfigure"): sys.stdout.reconfigure(encoding="utf-8",errors="replace")
if hasattr(sys.stderr,"reconfigure"): sys.stderr.reconfigure(encoding="utf-8",errors="replace")

import pandas as pd
import requests
requests.packages.urllib3.disable_warnings(requests.packages.urllib3.exceptions.InsecureRequestWarning)
from bs4 import BeautifulSoup
from openpyxl import load_workbook

BASE = "https://seenpro.net/"
USER = os.environ["SEENPRO_USERNAME"]
PASSWORD = os.environ["SEENPRO_PASSWORD"]
START = date.fromisoformat(os.getenv("RESCUE_START_DATE", "2000-01-01"))
TODAY = date.today()
REQUEST_DELAY = float(os.getenv("RESCUE_REQUEST_DELAY", "0.05"))
EXPORT_EVERY_STATIONS = max(1, int(os.getenv("RESCUE_EXPORT_EVERY_STATIONS", "5")))
OUT = Path("output")
FAILED = OUT / "failed-pages"
STATE = OUT / ".rescue-checkpoint.json"
FAST_STATE = OUT / ".rescue-checkpoint.pkl"
FILES = {
    "Company":"Company.xlsx", "Station":"Station.xlsx", "Store Information":"StoreInformation.xlsx",
    "Fuel Types":"FuelTypes.xlsx", "Fuel Prices":"FuelPrices.xlsx", "Pump Columns":"PumpColumns.xlsx",
    "Pump Monitoring":"PumpMonitoring.xlsx", "Pump History":"PumpHistory.xlsx", "Tanks":"Tanks.xlsx",
    "Customers":"Customers.xlsx", "Revenue Reports":"RevenueReports.xlsx",
}
ATTR = ["Company Name", "Station Name", "Station Id", "Company Account", "Station Account"]

def clean(x):
    if x is None: return None
    x = re.sub(r"\s+", " ", str(x)).strip()
    return x or None

def norm(x):
    x = unicodedata.normalize("NFD", clean(x) or "")
    return re.sub(r"[^a-z0-9]+", " ", "".join(c for c in x if not unicodedata.combining(c)).replace("đ","d").lower()).strip()

def repair_mojibake(value):
    """Repair UTF-8 text that was previously decoded as Windows-1252."""
    markers = ("Ã", "Â", "Ä", "Æ", "á»", "áº")
    if isinstance(value, str) and any(marker in value for marker in markers):
        try:
            return value.encode("cp1252").decode("utf-8")
        except (UnicodeEncodeError, UnicodeDecodeError):
            return value
    if isinstance(value, list): return [repair_mojibake(item) for item in value]
    if isinstance(value, set): return {repair_mojibake(item) for item in value}
    if isinstance(value, dict): return {repair_mojibake(k):repair_mojibake(v) for k,v in value.items()}
    return value

def unique_headers(vals):
    out=[]; seen={}
    for i,v in enumerate(vals):
        v=clean(v) or f"Column {i+1}"; seen[v]=seen.get(v,0)+1
        out.append(v if seen[v]==1 else f"{v} ({seen[v]})")
    return out

class Rescue:
    def __init__(self):
        self.s=requests.Session(); self.s.headers.update({"User-Agent":"SeenPro-Data-Rescue/2.0","Accept":"text/html,*/*"})
        self.rows={k:[] for k in FILES}; self.fail=[]; self.completed=set(); self.station_completed=set(); self.station_failed={}; self.current={}; self.last_dates={}
        OUT.mkdir(exist_ok=True); FAILED.mkdir(exist_ok=True)
        if FAST_STATE.exists():
            with FAST_STATE.open("rb") as fh: st=pickle.load(fh)
            st=repair_mojibake(st)
            self.rows.update(st.get("rows",{})); self.completed=set(st.get("completed",[])); self.station_completed=set(st.get("station_completed",[])); self.station_failed=st.get("station_failed",{}); self.fail=st.get("failures",[]); self.last_dates=st.get("last_dates",{})
        elif STATE.exists():
            st=repair_mojibake(json.loads(STATE.read_text("utf-8"))); self.rows.update(st.get("rows",{})); self.completed=set(st.get("completed",[])); self.station_completed=set(st.get("station_completed",[])); self.station_failed=st.get("station_failed",{}); self.fail=st.get("failures",[]); self.last_dates=st.get("last_dates",{})
        # Realtime pump monitoring is intentionally excluded from this rescue.
        self.rows["Pump Monitoring"]=[]
        self.completed={k for k in self.completed if not k.startswith("Pump Monitoring|")}
        self.fail=[f for f in self.fail if f.get("Module") != "Pump Monitoring"]
        empty_customer_ids={f.get("Station Account") for f in self.fail if f.get("Module")=="Customers" and f.get("Reason")=="no customer rows"}
        for station_id in empty_customer_ids:self.station_failed.pop(station_id,None)
        self.fail=[f for f in self.fail if not (f.get("Module")=="Customers" and f.get("Reason")=="no customer rows")]
        for module in ("Pump Columns","Tanks","Customers"):
            if not self.rows.get(module): self.completed={k for k in self.completed if not k.startswith(module+"|")}
        for module, rows in self.rows.items():
            if module != "Company":
                for row in rows: row.setdefault("Station Id",row.get("Station Account"))
        self.signatures={module:{hashlib.sha256(json.dumps(row,sort_keys=True,ensure_ascii=False,default=str).encode("utf-8")).digest() for row in rows} for module,rows in self.rows.items()}

    def checkpoint(self,write_excel=True):
        tmp=FAST_STATE.with_suffix(".tmp")
        payload={"rows":self.rows,"completed":sorted(self.completed),"station_completed":sorted(self.station_completed),"station_failed":self.station_failed,"failures":self.fail,"last_dates":self.last_dates}
        with tmp.open("wb") as fh: pickle.dump(payload,fh,protocol=pickle.HIGHEST_PROTOCOL)
        replaced=False
        for attempt in range(12):
            try:
                tmp.replace(FAST_STATE); replaced=True; break
            except PermissionError:
                time.sleep(min(5.0,0.5*(attempt+1)))
        if not replaced:
            print(f"WARNING: checkpoint is temporarily locked; will retry after next interval ({tmp})",flush=True)
        if write_excel:self.export()

    def request(self, method, endpoint, *, params=None, data=None, redirects=True, retry=True):
        url=urljoin(BASE,endpoint); last=None
        for attempt in range(4):
            if attempt or endpoint != "checklogin.php": time.sleep(REQUEST_DELAY)
            try:
                r=self.s.request(method,url,params=params,data=data,timeout=(15,45),allow_redirects=redirects,verify=False)
                # SeenPro sends UTF-8 pages without a reliable charset header.
                try:
                    r.content.decode("utf-8")
                    r.encoding="utf-8"
                except UnicodeDecodeError:
                    pass
                if r.status_code==429:
                    time.sleep(min(120,int(r.headers.get("Retry-After","20")))); continue
                if r.status_code in (401,403): raise RuntimeError(f"HTTP {r.status_code}")
                if r.status_code>=500: raise requests.HTTPError(f"HTTP {r.status_code}",response=r)
                if endpoint!="checklogin.php" and self.login_page(r): raise RuntimeError("login form returned")
                return r
            except (requests.RequestException,RuntimeError) as e:
                last=e
                if not retry or attempt==3: raise
                time.sleep(2**attempt)
        raise last

    @staticmethod
    def login_page(r):
        t=r.text.lower(); return "checklogin.php" in r.url.lower() or ('name="taikhoan"' in t and 'name="matkhau"' in t)

    def login(self):
        self.s.cookies.clear()
        self.request("POST","checklogin.php",data={"taikhoan":USER,"matkhau":PASSWORD,"btn-submit":""})
        if not self.s.cookies.get("PHPSESSID"): raise RuntimeError("SeenPro did not establish PHPSESSID")
        r=self.request("GET","view.php",params={"gl":"4","al":USER,"opt":"v"})
        if self.login_page(r): raise RuntimeError("authentication verification returned login form")
        return r.text

    def failed(self,module,reason,r=None,params=None):
        raw=(r.text if r is not None else ""); key=hashlib.sha256((module+str(params)+reason).encode()).hexdigest()[:12]
        path=FAILED/f"{module.replace(' ','_')}-{key}.html"; path.write_text(f"<!-- {reason}; {params} -->\n{raw}","utf-8")
        self.fail.append({**self.current,"Module":module,"Parameters":json.dumps(params or {},ensure_ascii=False),"Reason":reason,"Raw HTML":str(path)})

    def ctx(self): return {"Company Name":self.current.get("Company Name"),"Station Name":self.current.get("Station Name"),"Station Id":self.current.get("Station Id") or self.current.get("Station Account"),"Company Account":self.current.get("Company Account"),"Station Account":self.current.get("Station Account")}

    def add(self,module,row):
        full={**(self.ctx() if module not in ("Company","Station") else {}),**row}
        signature=json.dumps(full,sort_keys=True,ensure_ascii=False,default=str)
        digest=hashlib.sha256(signature.encode("utf-8")).digest()
        if digest not in self.signatures[module]: self.rows[module].append(full); self.signatures[module].add(digest)

    def tables(self,html,module):
        soup=BeautifulSoup(html,"lxml"); found=0
        for ti,table in enumerate(soup.select("table"),1):
            trs=table.select("tr"); header=next((tr for tr in trs if tr.select("th")),None)
            if not header: continue
            heads=unique_headers([x.get_text(" ",strip=True) for x in header.select("th,td")])
            for tr in trs[trs.index(header)+1:]:
                cells=tr.select("td"); vals=[clean(x.get_text(" ",strip=True)) for x in cells]
                if not vals or not any(vals): continue
                self.add(module,{"Table":ti,**{heads[i] if i<len(heads) else f"Column {i+1}":v for i,v in enumerate(vals)}}); found+=1
        return found

    def companies(self,html):
        soup=BeautifulSoup(html,"lxml"); out=[]
        for row in soup.select(".danh-sach .rowx.hover1"):
            g=lambda s: clean(row.select_one(s).get_text(" ",strip=True)) if row.select_one(s) else None
            account,name=g(".taiKhoan"),g(".hoTen")
            if account and name:
                x={"Company Account":account,"Company Name":name,"Phone":g(".dienThoai"),"Email":g(".email")}; self.add("Company",x); out.append(x)
        if not out: raise RuntimeError("no company rows parsed")
        return out

    def stations(self,company):
        r=self.request("GET","view.php",params={"gl":"3","al":company["Company Account"],"opt":"v"}); soup=BeautifulSoup(r.text,"lxml"); out=[]
        for row in soup.select(".danh-sach .rowx.hover1"):
            g=lambda s: clean(row.select_one(s).get_text(" ",strip=True)) if row.select_one(s) else None
            a,n=g(".taiKhoan"),g(".hoTen")
            if a and n:
                x={**company,"Station Account":a,"Station Id":a,"Station Name":n,"Phone":g(".dienThoai"),"Email":g(".email")}; self.add("Station",x); out.append(x)
        if not out: self.failed("Station","no station rows parsed",r,{"company":company["Company Account"]})
        return out

    def activate(self,station):
        r=self.request("GET","view.php",params={"gl":"2","al":station["Station Account"],"opt":"v"},redirects=False)
        if r.status_code!=302 or urlparse(r.headers.get("Location","")).path.rstrip("/")!="menu.php": raise RuntimeError(f"station activation expected 302 menu.php; got {r.status_code} {r.headers.get('Location')}")
        for page in ("menu.php","quanlycuahang.php","online.php"): self.request("GET",page)

    def recover_session(self):
        print(f"Session expired; saving checkpoint and restoring station {self.current.get('Station Id')}",flush=True)
        self.checkpoint(False)
        time.sleep(random.uniform(20,30))
        self.login()
        self.activate(self.current)
        print("Session restored",flush=True)

    def simple_module(self,name,endpoint,parser=None):
        key="|".join([name,self.current["Station Account"]])
        if key in self.completed:return True
        before=len(self.rows[name]); ok=True
        r=self.request("GET",endpoint)
        try: (parser or (lambda h:self.tables(h,name)))(r.text)
        except Exception as e:self.failed(name,str(e),r); ok=False
        else:self.completed.add(key)
        print(f"{name}: {len(self.rows[name])-before} rows",flush=True)
        # Persist the resumable state without rewriting every workbook after each
        # small module. Full Excel exports happen periodically at station level.
        self.checkpoint(False)
        return ok

    def store(self,html):
        soup=BeautifulSoup(html,"lxml"); root=soup.select_one("#thongTinCuaHang .noiDung")
        if not root: raise ValueError("store information root not found")
        row={}
        for x in root.select(".rowx"):
            l=x.select_one(".label");v=x.select_one(".value")
            if l and v: row[clean(l.get_text(" ",strip=True))]=clean(v.get_text(" ",strip=True))
        self.add("Store Information",row)

    def pump_columns(self,html):
        soup=BeautifulSoup(html,"lxml"); cards=soup.select(".boxContent .cotBom")
        if not cards: raise ValueError("no pump-column cards")
        for card in cards:
            link=card.select_one("a[href*='maCot']"); q=parse_qs(urlparse(link.get("href","")).query) if link else {}
            row={"Mã cột":(q.get("maCot") or [None])[0]}
            for x in card.select(".cotBomRight .row1"):
                l=x.select_one(".rowLeft");v=x.select_one(".rowRight")
                if l and v:
                    label=clean(l.get_text(" ",strip=True))
                    if label: row[label]=clean(v.get_text(" ",strip=True))
            if row["Mã cột"]:self.add("Pump Columns",row)

    def tanks(self,html):
        soup=BeautifulSoup(html,"lxml");cards=soup.select(".noiDung2 .boxBon")
        if not cards: raise ValueError("no tank cards")
        for card in cards:
            link=card.select_one("a[href*='mb']");q=parse_qs(urlparse(link.get("href","")).query) if link else {}
            heading=clean(card.select_one(".tenBon").get_text(" ",strip=True)) if card.select_one(".tenBon") else None
            parts=re.split(r"\s+-\s+",heading or "",maxsplit=1); stock=clean(card.select_one(".tonKho").get_text(" ",strip=True)) if card.select_one(".tonKho") else None
            if q.get("mb"):self.add("Tanks",{"Mã bồn":q["mb"][0],"Tên bồn":parts[0] or None,"Nhiên liệu":parts[1] if len(parts)>1 else None,"Tồn kho":stock})

    def customers(self,html):
        soup=BeautifulSoup(html,"lxml");rows=soup.select(".chiTiet > .rowx.setrow")
        if not rows: return
        for x in rows:
            phone=x.find_all(class_="dienThoai",recursive=False); g=lambda c: clean(c.get_text(" ",strip=True)) if c else None
            row={"Mã khách hàng":g(phone[1]) if len(phone)>1 else None,"Tên khách hàng":g(x.find(class_="tenKhachHang",recursive=False)),"Mã số thuế":g(phone[0]) if phone else None,"Địa chỉ":g(x.find(class_="diaChix",recursive=False)),"Người đại diện/Email":g(x.find(class_="nguoiDaiDien",recursive=False))}
            if row["Mã khách hàng"] and row["Tên khách hàng"]:self.add("Customers",row)

    def fuel(self,html):
        pairs=[]
        for m in re.finditer(r"(?:waitTimeUpdate|giaUpdate)\s*\(\s*(['\"])(.*?)\1\s*,\s*(['\"])(.*?)\3\s*,",html,re.I):
            p=(m.group(2),m.group(4))
            if p not in pairs:pairs.append(p)
        if not pairs: raise ValueError("no documented fuel polling descriptors")
        for user,fuel in pairs:
            self.add("Fuel Types",{"Fuel Name":fuel})
            wait=self.request("POST","waittimeupdate.php",data={"user":user,"tenNhienLieu":fuel}).text
            price=self.request("POST","giaupdate.php",data={"user":user,"tenNhienLieu":fuel}).text
            self.add("Fuel Prices",{"Fuel Name":fuel,"Effective/Update Time":clean(BeautifulSoup(wait,"lxml").get_text(" ",strip=True)),"Unit Price":clean(BeautifulSoup(price,"lxml").get_text(" ",strip=True))})

    def online(self,html):
        soup=BeautifulSoup(html,"lxml"); source="\n".join(x.string or x.get_text() for x in soup.select("script:not([src])")); desc=[]
        for m in re.finditer(r"\bgetValue[\w$]*\s*\(([^)]*)\)",source,re.S):
            if source[max(0,m.start()-20):m.start()].strip().endswith("function"):continue
            a=[clean(x.strip().strip("'\"")) for x in m.group(1).split(",")]
            if len(a)>=9 and all(a[:9]) and a[:9] not in desc:desc.append(a[:9])
        if not desc: raise ValueError("no complete realtime pump descriptors")
        for a in desc:
            mac,code,user,fuel,master,slave,connect,pump,state=a
            calls=[("Connection","getconnectstate.php",{"master":master,"maCot":code,"standardizedMAC":mac}),("Money","gettienhome.php",{"standardizedMAC":mac}),("Liters","getlithome.php",{"standardizedMAC":mac}),("Unit Price","getgiahome.php",{"user":user,"maNhienLieu":fuel}),("Totalizer","gettotal.php",{"master":master,"slave":slave}),("Pump State","getpumpstate.php",{"standardizedMAC":mac})]
            row={"Pump Code":code,"Fuel ID":fuel,"Observed At":datetime.now().astimezone().isoformat(),"Initial Pump State":state}
            for label,ep,payload in calls: row[label]=clean(BeautifulSoup(self.request("POST",ep,data=payload).text,"lxml").get_text(" ",strip=True))
            self.add("Pump Monitoring",row)

    def revenue(self,html,start,end):
        soup=BeautifulSoup(html,"lxml"); today=[clean(x.get_text(" ",strip=True)) for x in soup.select(".today-left .info .content")]
        labels=["Doanh thu hôm nay","Lít hôm nay","Số mã bơm hôm nay","Doanh thu hóa đơn hôm nay","Lít hóa đơn hôm nay","Số hóa đơn hôm nay"]
        if today:self.add("Revenue Reports",{"Từ ngày":str(start),"Đến ngày":str(end),"Nhóm":"Tổng quan",**{labels[i] if i<len(labels) else f"Giá trị {i+1}":v for i,v in enumerate(today)}})
        kinds=["Nhiên liệu","Cột bơm","Hóa đơn"]
        for gi,group in enumerate(soup.select(".baocaochitiet .boxGas")):
            for x in group.select(".boxData .rowx"):
                vals=[clean(c.get_text(" ",strip=True)) for c in x.select(".colx")]
                if any(vals):self.add("Revenue Reports",{"Từ ngày":str(start),"Đến ngày":str(end),"Nhóm":kinds[gi] if gi<len(kinds) else f"Nhóm {gi+1}",**{f"Giá trị {i+1}":v for i,v in enumerate(vals)}})
        if not today and not soup.select(".baocaochitiet .boxGas"): self.tables(html,"Revenue Reports")

    def month_ranges(self):
        d=START.replace(day=1)
        while d<=TODAY:
            e=min(TODAY,date(d.year,d.month,calendar.monthrange(d.year,d.month)[1])); yield max(START,d),e
            if e >= TODAY: break
            d=(e+timedelta(days=1)).replace(day=1)

    def dated(self,module,endpoint,params_fn,parser=None):
        station=self.current["Station Account"]; before=len(self.rows[module]); ok=True; processed_intervals=0
        for start,end in self.month_ranges():
            key=f"{module}|{station}|{start}|{end}"
            if key in self.completed:continue
            params=params_fn(start,end); r=None
            parse=parser or (lambda h,a,b:self.tables(h,module))
            try:
                r=self.request("GET",endpoint,params=params); parse(r.text,start,end)
                self.completed.add(key); self.last_dates[f"{module}|{station}"]=str(end)
                processed_intervals+=1
                if processed_intervals % 12 == 0 or end >= TODAY:
                    self.checkpoint(False)
                    print(f"{module} progress: {end} ({len(self.rows[module])-before} new rows)",flush=True)
            except Exception as e:
                reason=str(e)
                recoverable=("login form returned" in reason or "HTTP 401" in reason or "HTTP 403" in reason or "RemoteDisconnected" in reason)
                if recoverable:
                    try:
                        self.recover_session()
                        r=self.request("GET",endpoint,params=params); parse(r.text,start,end)
                        self.completed.add(key); self.last_dates[f"{module}|{station}"]=str(end)
                        processed_intervals+=1
                        if processed_intervals % 12 == 0 or end >= TODAY:self.checkpoint(False)
                        continue
                    except Exception as retry_error: e=retry_error
                self.failed(module,str(e),r,params); self.checkpoint(False); ok=False
        print(f"{module}: {len(self.rows[module])-before} rows",flush=True)
        self.checkpoint(False)
        return ok

    def export(self):
        for mod,filename in FILES.items():
            rows=self.rows.get(mod,[]); cols=[]
            for c in (ATTR if mod not in ("Company",) else []):
                if c not in cols:cols.append(c)
            for row in rows:
                for c in row:
                    if c not in cols:cols.append(c)
            if not cols: cols=["No data recovered"]
            target=OUT/filename; pending=OUT/(target.stem+".pending.xlsx")
            pd.DataFrame(rows,columns=cols).to_excel(pending,index=False)
            try: pending.replace(target)
            except PermissionError: print(f"WARNING: {target} is locked; latest data kept in {pending}",flush=True)
        if self.fail:
            target=OUT/"FailedPages.xlsx"; pending=OUT/"FailedPages.pending.xlsx"
            pd.DataFrame(self.fail).to_excel(pending,index=False)
            try: pending.replace(target)
            except PermissionError: print(f"WARNING: {target} is locked; latest data kept in {pending}",flush=True)

    def run(self):
        html=self.login(); companies=self.companies(html); self.checkpoint(False)
        stations=[]
        for ci,co in enumerate(companies,1):
            print(f"Company {ci}/{len(companies)}",flush=True); stations.extend(self.stations(co))
        print(f"Stations discovered: {len(stations)}",flush=True)
        for si,st in enumerate(stations,1):
            sid=st["Station Id"]; print(f"Station {si}/{len(stations)}: {st['Station Name']}",flush=True)
            if sid in self.station_completed: print("Station already completed",flush=True); continue
            self.current=st; station_ok=True
            try:self.activate(st)
            except Exception as e:self.failed("Station Activation",str(e)); station_ok=False
            if station_ok:
                actions=[
                    ("Store Information",lambda:self.simple_module("Store Information","thongtincuahang.php",self.store)),
                    ("Fuel Prices",lambda:self.simple_module("Fuel Prices","quanlygia.php",self.fuel)),
                    ("Pump Columns",lambda:self.simple_module("Pump Columns","danhsachcotbom.php",self.pump_columns)),
                    ("Tanks",lambda:self.simple_module("Tanks","khohang.php",self.tanks)),
                    ("Customers",lambda:self.simple_module("Customers","khachhang.php",self.customers)),
                    ("Pump History",lambda:self.dated("Pump History","theodoibanhang.php",lambda a,b:{"t1":str(a),"t2":str(b),"kh":"","cb":"","nl":"","dkt":"","ts":"","dkl":"","ls":"","tt":"","sx":"","start":"0"})),
                    ("Revenue Reports",lambda:self.dated("Revenue Reports","baocao.php",lambda a,b:{"t1":str(a),"g1":"","t2":str(b),"g2":""},self.revenue)),
                ]
                for module,action in actions:
                    try: station_ok = bool(action()) and station_ok
                    except Exception as e: self.failed(module,str(e)); self.checkpoint(); station_ok=False
            if station_ok:
                self.station_completed.add(sid); self.station_failed.pop(sid,None); print("Station completed",flush=True)
            else:
                self.station_failed[sid]="one or more station modules unresolved"; print("Station FAILED",flush=True)
            self.checkpoint(si % EXPORT_EVERY_STATIONS == 0)
        self.export(); self.verify(); return companies

    def verify(self):
        for f in FILES.values():
            wb=load_workbook(OUT/f,read_only=True,data_only=True); ws=wb.active
            if ws.max_row<1 or not any(c.value for c in ws[1]):raise RuntimeError(f"invalid workbook {f}")
            wb.close()

if __name__=="__main__":
    r=Rescue()
    try:
        companies=r.run(); status="COMPLETE" if len(r.station_completed)==len(r.rows["Station"]) else "FAILED"
    except Exception as e:
        r.failed("Crawler",repr(e)); r.checkpoint(); status="BLOCKED"; print(f"FATAL: {e}",file=sys.stderr)
    print(json.dumps({"status":status,"output":str(OUT.resolve()),"rows":{FILES[k]:len(v) for k,v in r.rows.items()},"companies":len(r.rows["Company"]),"stations_discovered":len(r.rows["Station"]),"stations_processed":len(r.station_completed),"stations_failed":len(r.station_failed),"failed_pages":len(r.fail),"last_dates":r.last_dates,"unsupported":["Suppliers","Employees","Sales"]},ensure_ascii=False,indent=2))
    sys.exit(0 if status=="COMPLETE" else 2)
