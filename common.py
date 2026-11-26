import UnityPy, os
from UnityPy.helpers.TypeTreeGenerator import TypeTreeGenerator
from UnityPy.helpers.TypeTreeNode import TypeTreeNode
GAME_DIR=os.environ.get("A11_GAME_DIR", os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
D=os.path.join(GAME_DIR,"A11_Data")
class FixedGen(TypeTreeGenerator):
    def get_nodes_up(self, assembly, fullname):
        key=(assembly,fullname)
        if key in self.cache: return self.cache[key]
        if not assembly.endswith(".dll"): assembly+=".dll"
        b=self.get_nodes(assembly, fullname)
        types=[x.m_Type for x in b]
        for i,x in enumerate(b):
            if x.m_Type=="string" and i+3<len(b) and b[i+1].m_Level==x.m_Level+1 and b[i+3].m_Level==x.m_Level+2 and b[i+3].m_Type!="char":
                types[i]="vector"
        node=TypeTreeNode.from_list([TypeTreeNode(x.m_Level,types[i],x.m_Name,0,0,m_MetaFlag=x.m_MetaFlag) for i,x in enumerate(b)])
        self.cache[key]=node; return node
def load(*files, path=None):
    base=path or D
    env=UnityPy.load(*[os.path.join(base,f) for f in files]) if files else UnityPy.load(base)
    g=FixedGen("2017.4.18f1")
    g.load_local_dll_folder(os.path.join(D,"Managed"))
    env.typetree_generator=g
    return env
