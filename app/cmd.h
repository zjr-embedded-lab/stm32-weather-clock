#ifndef __CMD_H__
#define __CMD_H__

/*
 * cmd.h -- 串口命令行接口
 *
 * 支持的命令：
 *
 *   wifi list              -- 列出所有已保存的 WiFi
 *   wifi add <ssid> <pwd>  -- 添加/更新一条 WiFi
 *   wifi del <index>       -- 删除第 N 条 WiFi（从 0 开始）
 *   wifi clear             -- 删除所有 WiFi
 *
 *   city list              -- 列出所有已保存的城市
 *   city add <name> <loc>  -- 添加城市（name=显示名, loc=Seniverse location）
 *   city del <index>       -- 删除第 N 个城市
 *   city switch <index>    -- 切换到第 N 个城市
 *
 *   help                   -- 显示帮助
 */

/* 初始化串口命令系统（注册 console 回调 + 创建处理任务） */
void cmd_init(void);

#endif /* __CMD_H__ */
