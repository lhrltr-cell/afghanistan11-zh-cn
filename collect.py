import json,re,collections
WL=re.compile(r'^(m_Text|m_Options\.m_Options\[\]\.m_Text|_title|_subtitle|_description|_content(?!ArmyShortName)\w+\._(value|altValue)(\[\])?|_scenarioObjectives\[\]\._title|_scenarioObjectives\[\]\._contentTitle\._(value|altValue)|_instructions\[\]\._body(Mobile)?|_awardTitle|_awardDescription|_biography|_effectTitle\d|_effectLine\d|_electedHeadline|_missionBriefing|_objectiveSummary|(_targets\[\]\.)?_timelineNoticeText|_noticeText|_message|_displayName|_text|_tooltipText(\._value|\._altValue)?|_tooltip|_toolTip|_tooltipPattern|_(build|join|leave)ConvoyTooltip|_completionNotification|_notification|_(unitRefueled|insufficientSupply|unitHealed|unitAlreadyAtFullSupply|detected|disarmed)Message|_sendToHealText|_baseName|_pattern|title|prefix|_headline|_body|_bullets\[\]|_hints\[\]|_rankNames\[\]|_dlcName|_titleFormat)$')
def main():
    d=json.load(open('mb_texts.json',encoding='utf-8'))
    units=collections.OrderedDict(); fields=collections.Counter()
    for f,pid,sc,n,p,v in d:
        k=re.sub(r'\[\d+\]','[]',p)
        if not WL.match(k): continue
        if not re.search(r'[A-Za-z]{2}',v): continue
        if k=='_pattern' and 'hz' in v: continue
        fields[k]+=1
        units.setdefault(v,[]).append(k)
    print(len(units), sum(len(v) for v in units), sum(len(v.split()) for v in units))
    json.dump(list(units.keys()),open('mb_units.json','w',encoding='utf-8'),ensure_ascii=False,indent=0)
    for k in ['_loadouts[].name','_armyName','_contentArmyName._value','title','_subtitle']:
        print(k, sorted(set(v for v,ks in units.items() if k in ks))[:40])
if __name__=='__main__': main()
