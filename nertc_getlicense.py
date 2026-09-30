import requests
import hashlib
import time
import random
import string

# ================= 配置区域 (请在此处修改) =================
# 1. 从网易云信控制台获取的 AppKey
APP_KEY = "7b395237361263b203dc1b1151cbef91" 

# 2. 从网易云信控制台获取的 AppSecret (用于计算签名，不要泄露)
APP_SECRET = "0e5fd74f5d62"

# 3. 你要查询/激活的 License Key
LICENSE_KEY = "90:70:69:33:11:d0" 
# =========================================================

def generate_nonce(length=10):
    """生成随机 Nonce"""
    return ''.join(random.choices(string.ascii_lowercase + string.digits, k=length))

def generate_checksum(app_secret, nonce, cur_time):
    """计算 CheckSum: SHA1(AppSecret + Nonce + CurTime)"""
    raw_str = f"{app_secret}{nonce}{cur_time}"
    return hashlib.sha1(raw_str.encode('utf-8')).hexdigest()

def query_license():
    url = "https://nrtc-plugins.yunxinapi.com/v2/license/query"
    
    # 1. 准备时间戳 (UTC 秒)
    cur_time = int(time.time())
    
    # 2. 生成随机数
    nonce = generate_nonce()
    
    # 3. 计算签名
    check_sum = generate_checksum(APP_SECRET, nonce, cur_time)
    
    # 4. 构建 Headers
    headers = {
        "Content-Type": "application/json; charset=utf-8",
        "AppKey": APP_KEY,
        "Nonce": nonce,
        "CurTime": str(cur_time),
        "CheckSum": check_sum
    }
    
    # 5. 构建 Body
    payload = {
        "licenseKey": LICENSE_KEY
    }
    
    print(f"正在查询 License...")
    print(f"AppKey: {APP_KEY}")
    print(f"License: {LICENSE_KEY}")
    print("-" * 30)
    
    try:
        response = requests.post(url, headers=headers, json=payload)
        
        print(f"状态码: {response.status_code}")
        print(f"响应内容: {response.text}")
        
        if response.status_code == 200:
            data = response.json()
            if data.get("success"):
                print("\n✅ 查询成功！")
                # Save the license token to a file to avoid terminal truncation
                license_token = data.get("data", {}).get("license", "")
                if license_token:
                    with open("license_token.txt", "w") as f:
                        f.write(license_token)
                    print(f"License token 已保存到 license_token.txt")
            else:
                print(f"\n❌ 查询失败: {data.get('message', '未知错误')}")
        else:
            print(f"\n❌ HTTP 请求失败: {response.status_code}")
            
    except Exception as e:
        print(f"发生异常: {e}")

if __name__ == "__main__":
    # 检查配置是否修改
    if "你的_AppKey" in APP_KEY or "你的_AppSecret" in APP_SECRET:
        print("⚠️ 错误：请先在代码中填写真实的 AppKey 和 AppSecret！")
    else:
        query_license()
