#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <vector>
#include <unordered_map>
#include <string>
#include <iostream>
#include <filesystem>
#include <algorithm>
#include <stdexcept>
#include <cmath>
#include <type_traits>
#include <cstddef>
#include <cctype>
using namespace glm;
mat4 matrix(const aiMatrix4x4& a){return transpose(mat4(a.a1,a.a2,a.a3,a.a4,a.b1,a.b2,a.b3,a.b4,a.c1,a.c2,a.c3,a.c4,a.d1,a.d2,a.d3,a.d4));}
vec3 v3(aiVector3D a){return {a.x,a.y,a.z};}
quat q4(aiQuaternion a){return {a.w,a.x,a.y,a.z};}
GLuint shader(GLenum type,const char* src){GLuint s=glCreateShader(type);glShaderSource(s,1,&src,nullptr);glCompileShader(s);GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char log[4096];glGetShaderInfoLog(s,4096,nullptr,log);throw std::runtime_error(log);}return s;}
GLuint program(){const char* vs=R"(#version 330 core
layout(location=0) in vec3 p;layout(location=1) in vec3 n;layout(location=2) in vec2 uv;uniform mat4 mvp;uniform mat4 model;out vec3 N;out vec2 U;void main(){gl_Position=mvp*vec4(p,1);N=mat3(transpose(inverse(model)))*n;U=vec2(uv.x,1.0-uv.y);})";const char* fs=R"(#version 330 core
in vec3 N;in vec2 U;uniform sampler2D tex;uniform vec4 tint;uniform int flipUV;uniform int debugMode;out vec4 color;
void main(){
    vec4 raw=texture(tex,flipUV!=0?U:vec2(U.x,1.0-U.y));
    vec3 normal=length(N)>0.00001?normalize(N):vec3(0,1,0);
    if(debugMode==2){color=vec4(0.7,0.7,0.7,1);return;}
    if(debugMode==3){color=vec4(normal*0.5+0.5,1);return;}
    if(debugMode==1){color=vec4(raw.rgb,1);return;}
    vec4 c=raw*tint;
    if(c.a<0.5)discard;
    float l=0.75+0.25*max(dot(normal,normalize(vec3(0.5,1,0.7))),0.0);
    color=vec4(c.rgb*l,c.a);
})";GLuint p=glCreateProgram(),a=shader(GL_VERTEX_SHADER,vs),b=shader(GL_FRAGMENT_SHADER,fs);glAttachShader(p,a);glAttachShader(p,b);glLinkProgram(p);glDeleteShader(a);glDeleteShader(b);GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok)throw std::runtime_error("Shader link failed");return p;}
struct Vertex{vec3 p,n;vec2 uv;};
struct Mesh{GLuint vao=0,vbo=0,ebo=0,tex=0;GLsizei count=0;vec4 tint{1};std::vector<Vertex> base,posed;const aiMesh* src=nullptr;const aiNode* node=nullptr;};
GLuint texture(const unsigned char* pixels,int w,int h){GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);glGenerateMipmap(GL_TEXTURE_2D);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);return t;}
void upload(Mesh& m,const std::vector<unsigned>& idx){glGenVertexArrays(1,&m.vao);glBindVertexArray(m.vao);glGenBuffers(1,&m.vbo);glBindBuffer(GL_ARRAY_BUFFER,m.vbo);glBufferData(GL_ARRAY_BUFFER,m.base.size()*sizeof(Vertex),m.base.data(),GL_DYNAMIC_DRAW);glGenBuffers(1,&m.ebo);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m.ebo);glBufferData(GL_ELEMENT_ARRAY_BUFFER,idx.size()*sizeof(unsigned),idx.data(),GL_STATIC_DRAW);for(int i=0;i<3;++i){glEnableVertexAttribArray(i);glVertexAttribPointer(i,i==2?2:3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)(i==0?offsetof(Vertex,p):i==1?offsetof(Vertex,n):offsetof(Vertex,uv)));}m.count=(GLsizei)idx.size();}
template<class K,class V,class F> V sample(const K* keys,unsigned count,double t,V fallback,F convert){if(!count)return fallback;if(count==1||t<=keys[0].mTime)return convert(keys[0].mValue);for(unsigned i=1;i<count;++i)if(t<=keys[i].mTime){float a=float((t-keys[i-1].mTime)/(keys[i].mTime-keys[i-1].mTime));if constexpr(std::is_same_v<V,quat>)return normalize(slerp(convert(keys[i-1].mValue),convert(keys[i].mValue),a));else return mix(convert(keys[i-1].mValue),convert(keys[i].mValue),a);}return convert(keys[count-1].mValue);}
struct Model{Assimp::Importer importer;const aiScene* scene;std::vector<Mesh> meshes;std::unordered_map<std::string,mat4> globals;std::unordered_map<std::string,const aiNodeAnim*> channels;std::filesystem::path directory; std::unordered_map<std::string,GLuint> textures; bool fbx=false; GLuint white;float scale=1;vec3 center{0};
Model(const std::string& path){directory=std::filesystem::absolute(path).parent_path(); auto ext=std::filesystem::path(path).extension().string(); std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));}); fbx=ext==".fbx"; scene=importer.ReadFile(path,aiProcess_Triangulate|aiProcess_GenSmoothNormals|aiProcess_LimitBoneWeights);if(!scene||!scene->mRootNode)throw std::runtime_error(importer.GetErrorString());if(!scene->HasMeshes())throw std::runtime_error("Model has no meshes"); std::cout<<"Model: "<<path<<" | meshes: "<<scene->mNumMeshes<<" | animations: "<<scene->mNumAnimations<<"\n"; unsigned char px[]={255,255,255,255};white=texture(px,1,1);load(scene->mRootNode);pose(nullptr,0);vec3 lo(1e20f),hi(-1e20f);for(auto& m:meshes)for(auto& v:m.posed){lo=min(lo,v.p);hi=max(hi,v.p);}scale=2.5f/std::max(hi.y-lo.y,0.001f);center={(lo.x+hi.x)/2,lo.y,(lo.z+hi.z)/2};for(unsigned i=0;i<scene->mNumAnimations;++i)std::cout<<i<<": "<<scene->mAnimations[i]->mName.C_Str()<<"\n";}
GLuint loadTexture(const aiString& name){
    std::string key=name.C_Str(); auto cached=textures.find(key); if(cached!=textures.end())return cached->second;
    GLuint result=white; const aiTexture* t=scene->GetEmbeddedTexture(key.c_str());
    if(t){
        if(t->mHeight==0){int w,h,n; auto pixels=stbi_load_from_memory(reinterpret_cast<const unsigned char*>(t->pcData),static_cast<int>(t->mWidth),&w,&h,&n,4); if(pixels){result=texture(pixels,w,h);stbi_image_free(pixels);}}
        else {std::vector<unsigned char> rgba; for(unsigned k=0;k<t->mWidth*t->mHeight;++k){auto x=t->pcData[k];rgba.insert(rgba.end(),{x.r,x.g,x.b,x.a});}result=texture(rgba.data(),t->mWidth,t->mHeight);}
    } else {
        std::string normalized=key;std::replace(normalized.begin(),normalized.end(),'\\','/');std::filesystem::path ref(normalized);
        for(const auto& candidate: {directory/ref, directory/ref.filename(),directory/"textures"/ref.filename()}){
            int w,h,n; auto pixels=stbi_load(candidate.string().c_str(),&w,&h,&n,4); if(pixels){result=texture(pixels,w,h);stbi_image_free(pixels);break;}
        }
    }
    if(result==white)std::cerr<<"Texture not loaded: "<<key<<"\n";
    textures[key]=result;return result;
}
void load(const aiNode* node){
    for(unsigned j=0;j<node->mNumMeshes;++j){
        Mesh m; m.node=node;m.src=scene->mMeshes[node->mMeshes[j]];auto s=m.src;
        auto mat=scene->mMaterials[s->mMaterialIndex];aiColor4D c;
        if(mat->Get(AI_MATKEY_BASE_COLOR,c)==AI_SUCCESS||mat->Get(AI_MATKEY_COLOR_DIFFUSE,c)==AI_SUCCESS)m.tint={c.r,c.g,c.b,c.a};
        aiString path;unsigned uvIndex=0;m.tex=white;
        if(mat->GetTexture(aiTextureType_BASE_COLOR,0,&path,nullptr,&uvIndex)==AI_SUCCESS||mat->GetTexture(aiTextureType_DIFFUSE,0,&path,nullptr,&uvIndex)==AI_SUCCESS)m.tex=loadTexture(path);
        // FBX diffuse may be black even when a valid diffuse texture exists.
        if(fbx && m.tex!=white) m.tint=vec4(1);
        else if(fbx && std::max({m.tint.r,m.tint.g,m.tint.b})<0.05f) m.tint=vec4(0.7f,0.7f,0.7f,1);
        std::cout<<"Material: "<<mat->GetName().C_Str()<<" | texture: "<<(m.tex!=white?"loaded":"fallback")<<" | tint: "<<m.tint.r<<","<<m.tint.g<<","<<m.tint.b<<"\n";
        if(uvIndex>=AI_MAX_NUMBER_OF_TEXTURECOORDS||!s->HasTextureCoords(uvIndex))uvIndex=0;
        for(unsigned i=0;i<s->mNumVertices;++i)m.base.push_back({v3(s->mVertices[i]),s->HasNormals()?v3(s->mNormals[i]):vec3(0,1,0),s->HasTextureCoords(uvIndex)?vec2(s->mTextureCoords[uvIndex][i].x,s->mTextureCoords[uvIndex][i].y):vec2(0)});
        std::vector<unsigned> idx;for(unsigned i=0;i<s->mNumFaces;++i)if(s->mFaces[i].mNumIndices==3)for(unsigned k=0;k<3;++k)idx.push_back(s->mFaces[i].mIndices[k]);
        upload(m,idx);meshes.push_back(std::move(m));
    }
    for(unsigned i=0;i<node->mNumChildren;++i)load(node->mChildren[i]);
}
void hierarchy(const aiNode* n,mat4 parent,double t){mat4 local=matrix(n->mTransformation);auto it=channels.find(n->mName.C_Str());if(it!=channels.end()){auto a=it->second;aiVector3D s,p;aiQuaternion r;n->mTransformation.Decompose(s,r,p);vec3 P=sample(a->mPositionKeys,a->mNumPositionKeys,t,v3(p),v3),S=sample(a->mScalingKeys,a->mNumScalingKeys,t,v3(s),v3);quat R=sample(a->mRotationKeys,a->mNumRotationKeys,t,q4(r),q4);local=translate(mat4(1),P)*mat4_cast(R)*glm::scale(mat4(1),S);}mat4 g=parent*local;globals[n->mName.C_Str()]=g;for(unsigned i=0;i<n->mNumChildren;++i)hierarchy(n->mChildren[i],g,t);}
void pose(const aiAnimation* a,double seconds){channels.clear();double t=0;if(a){double rate=a->mTicksPerSecond>0?a->mTicksPerSecond:25;t=a->mDuration>0?std::fmod(seconds*rate,a->mDuration):0;for(unsigned i=0;i<a->mNumChannels;++i)channels[a->mChannels[i]->mNodeName.C_Str()]=a->mChannels[i];}hierarchy(scene->mRootNode,mat4(1),t);for(auto& m:meshes){m.posed=m.base;std::vector<float> weights(m.base.size(),0);for(auto& v:m.posed){v.p=vec3(0);v.n=vec3(0);}for(unsigned b=0;b<m.src->mNumBones;++b){auto bone=m.src->mBones[b];mat4 g=globals.at(bone->mName.C_Str())*matrix(bone->mOffsetMatrix);mat3 normal=transpose(inverse(mat3(g)));for(unsigned k=0;k<bone->mNumWeights;++k){auto w=bone->mWeights[k];auto i=w.mVertexId;if(i>=m.base.size())continue;m.posed[i].p+=vec3(g*vec4(m.base[i].p,1))*w.mWeight;m.posed[i].n+=normal*m.base[i].n*w.mWeight;weights[i]+=w.mWeight;}}mat4 g=globals.at(m.node->mName.C_Str());for(size_t i=0;i<m.base.size();++i){auto& v=m.posed[i];if(weights[i]>0){v.p/=weights[i];v.n=normalize(v.n);}else{v.p=vec3(g*vec4(m.base[i].p,1));v.n=normalize(transpose(inverse(mat3(g)))*m.base[i].n);}}glBindBuffer(GL_ARRAY_BUFFER,m.vbo);glBufferSubData(GL_ARRAY_BUFFER,0,m.posed.size()*sizeof(Vertex),m.posed.data());}}
};

// Procedural city: static geometry grouped by material, no external assets.
struct City {
    struct Batch { Mesh mesh; std::vector<unsigned> indices; };
    struct Bounds { float x0,x1,z0,z1; };
    std::vector<Batch> batches;
    std::vector<Bounds> buildings;
    static constexpr float extent=60.0f;
    void face(Batch& b,vec3 a,vec3 c,vec3 d,vec3 e,vec3 n) {
        unsigned k=static_cast<unsigned>(b.mesh.base.size());
        b.mesh.base.insert(b.mesh.base.end(),{{a,n,{0,0}},{c,n,{1,0}},{d,n,{1,1}},{e,n,{0,1}}});
        b.indices.insert(b.indices.end(),{k,k+1,k+2,k,k+2,k+3});
    }
    void box(int m,float x,float y,float z,float w,float h,float depth) {
        auto& b=batches[m];float l=x-w/2,r=x+w/2,f=z-depth/2,k=z+depth/2,t=y+h;
        face(b,{l,t,f},{l,t,k},{r,t,k},{r,t,f},{0,1,0});
        face(b,{l,y,k},{l,y,f},{l,t,f},{l,t,k},{-1,0,0});
        face(b,{r,y,f},{r,y,k},{r,t,k},{r,t,f},{1,0,0});
        face(b,{l,y,f},{r,y,f},{r,t,f},{l,t,f},{0,0,-1});
        face(b,{r,y,k},{l,y,k},{l,t,k},{r,t,k},{0,0,1});
    }
    explicit City(GLuint white) {
        const vec4 colors[]={{.16f,.18f,.21f,1},{.55f,.57f,.59f,1},{.86f,.75f,.39f,1},{.38f,.45f,.51f,1},{.54f,.49f,.43f,1},{.32f,.36f,.42f,1},{.13f,.26f,.36f,1},{.76f,.87f,.92f,1}};
        batches.resize(8);
        for(int i=0;i<8;++i){batches[i].mesh.tex=white;batches[i].mesh.tint=colors[i];}
        box(0,0,-.12f,0,120,.12f,120);
        for(int x=-3;x<3;++x)for(int z=-3;z<3;++z){
            float cx=(x+.5f)*20,cz=(z+.5f)*20;
            box(1,cx,0,cz,13,.12f,13);
            if((x==0||x==-1)&&(z==0||z==-1))continue; // central plaza
            unsigned hash=static_cast<unsigned>((x+3)*37+(z+3)*71);
            for(int i=0;i<2;++i){
                float bx=cx+(i?3.2f:-3.2f),bz=cz;
                float h=6.f+float((hash*17+i*31)%19);
                int material=3+int((hash+i)%3);
                box(material,bx,.12f,bz,5.5f,h,10.f);
                box(5,bx,h+.12f,bz,5.8f,.32f,10.3f);
                buildings.push_back({bx-2.75f,bx+2.75f,bz-5,bz+5});
                for(float y=1.1f;y<h-.6f;y+=1.8f){
                    for(float u=-1.8f;u<=1.8f;u+=1.8f){
                        box(6,bx+u,y,bz-5.025f,1.1f,.9f,.05f);
                        box(6,bx+u,y,bz+5.025f,1.1f,.9f,.05f);
                    }
                    for(float u=-3.6f;u<=3.6f;u+=1.8f){
                        box(6,bx-2.775f,y,bz+u,.05f,.9f,1.1f);
                        box(6,bx+2.775f,y,bz+u,.05f,.9f,1.1f);
                    }
                }
            }
        }
        for(int road=-2;road<=2;++road)for(int segment=-3;segment<3;++segment){
            float r=road*20.f,c=(segment+.5f)*20.f;
            for(int j=-2;j<=2;++j){
                box(2,r,.005f,c+j*2.4f,.15f,.015f,1.2f);
                box(2,c+j*2.4f,.005f,r,1.2f,.015f,.15f);
            }
            for(int j=-3;j<=3;++j){
                box(7,r+j*.65f,.005f,c-6.8f,.32f,.015f,1.25f);
                box(7,c-6.8f,.005f,r+j*.65f,1.25f,.015f,.32f);
            }
        }
        for(auto& b:batches)if(!b.indices.empty())upload(b.mesh,b.indices);
    }
    bool blocked(vec3 p) const {
        constexpr float radius=.65f;
        if(std::abs(p.x)>extent-radius||std::abs(p.z)>extent-radius)return true;
        for(const auto& b:buildings)
            if(p.x>b.x0-radius&&p.x<b.x1+radius&&p.z>b.z0-radius&&p.z<b.z1+radius)return true;
        return false;
    }
    void move(vec3& p,vec3 delta) const {
        vec3 next=p;next.x+=delta.x;if(!blocked(next))p.x=next.x;
        next=p;next.z+=delta.z;if(!blocked(next))p.z=next.z;
    }
};

struct OrbitCamera {
    float yaw = 0.0f;
    float pitch = glm::radians(22.0f);
    float distance = 7.5f;
    double lastX = 0.0, lastY = 0.0;
    bool dragging = false;

    void attach(GLFWwindow* window) {
        glfwSetWindowUserPointer(window, this);
        glfwSetScrollCallback(window, [](GLFWwindow* w, double, double y) {
            auto* camera = static_cast<OrbitCamera*>(glfwGetWindowUserPointer(w));
            camera->distance = std::clamp(
                camera->distance * static_cast<float>(std::exp(-y * 0.15)),
                2.0f, 30.0f);
        });
    }

    void update(GLFWwindow* window, float dt) {
        double x, y;
        glfwGetCursorPos(window, &x, &y);
        bool down = glfwGetWindowAttrib(window, GLFW_FOCUSED) &&
                    glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
        if (down && dragging) {
            yaw += static_cast<float>(x - lastX) * 0.005f;
            pitch -= static_cast<float>(y - lastY) * 0.005f;
        }
        dragging = down;
        lastX = x;
        lastY = y;
        yaw += (float(glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS) -
                float(glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS)) * dt * 1.8f;
        yaw = std::remainder(yaw, glm::radians(360.0f));
        pitch = std::clamp(pitch, glm::radians(5.0f), glm::radians(85.0f));
    }

    vec3 forward() const { return vec3(std::sin(yaw), 0, -std::cos(yaw)); }
    vec3 right() const { return vec3(std::cos(yaw), 0, std::sin(yaw)); }

    mat4 view(const vec3& position) const {
        vec3 target = position + vec3(0, 1.2f, 0);
        vec3 eye = target - forward() * (distance * std::cos(pitch))
                   + vec3(0, distance * std::sin(pitch), 0);
        return glm::lookAt(eye, target, vec3(0, 1, 0));
    }
};

int main(int argc,char** argv){try{if(!glfwInit())throw std::runtime_error("GLFW init failed");glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);auto w=glfwCreateWindow(1280,720,"LeoGL - OpenGL",nullptr,nullptr);if(!w)throw std::runtime_error("Window failed");glfwMakeContextCurrent(w);glewExperimental=GL_TRUE;if(glewInit()!=GLEW_OK)throw std::runtime_error("GLEW failed");glfwSwapInterval(1);glEnable(GL_DEPTH_TEST);GLuint p=program();auto path=argc>1?std::filesystem::path(argv[1]):std::filesystem::absolute(argv[0]).parent_path()/"assets/MS-Leo_Sketchfab.glb";Model model(path.string());City city(model.white);vec3 pos(0);float yaw=0; OrbitCamera camera; camera.attach(w);double last=glfwGetTime(),clock=0;int run=-1;
// Prefer running.001, but accept other exported running actions.
int bestScore = -1;
for (unsigned i = 0; i < model.scene->mNumAnimations; ++i) {
    const auto* anim = model.scene->mAnimations[i];
    std::string name = anim->mName.C_Str();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c){return static_cast<char>(std::tolower(c));});
    int score = -1;
    if (name == "running.001") score = 300;
    else if (name.find("running.001") != std::string::npos) score = 200;
    else if (name.find("running") != std::string::npos || name.find("run") != std::string::npos) score = 100;
    if (score >= 0 && anim->mNumChannels > 0 && (score > bestScore || (score == bestScore && anim->mNumChannels > model.scene->mAnimations[run]->mNumChannels))) {
        run = static_cast<int>(i);
        bestScore = score;
    }
}
if (run >= 0) std::cout << "Running animation: " << model.scene->mAnimations[run]->mName.C_Str() << "\n";
else std::cerr << "No running animation found; check exported action names.\n";

int preview = run >= 0 ? run : (model.scene->mNumAnimations ? 0 : -1);
int previousClip = -1;
bool nextWasDown=false, uvWasDown=false, flipUV=!model.fbx; bool debugWasDown=false; int debugMode=0;
auto key=[&](int k){return glfwGetKey(w,k)==GLFW_PRESS;};while(!glfwWindowShouldClose(w)){glfwPollEvents();bool debugDown=key(GLFW_KEY_F5);if(debugDown&&!debugWasDown){debugMode=(debugMode+1)%4;const char* modes[]={"Lit","Texture only","Gray","Normals"};std::cout<<"Render mode: "<<modes[debugMode]<<"\n";}debugWasDown=debugDown;bool uvDown=key(GLFW_KEY_F4);if(uvDown&&!uvWasDown){flipUV=!flipUV;std::cout<<"UV flip: "<<flipUV<<"\n";}uvWasDown=uvDown;bool nextDown=key(GLFW_KEY_F2);if(nextDown&&!nextWasDown&&model.scene->mNumAnimations){preview=(preview+1)%static_cast<int>(model.scene->mNumAnimations);previousClip=-1;std::cout<<"Preview animation: "<<model.scene->mAnimations[preview]->mName.C_Str()<<"\n";}nextWasDown=nextDown;double now=glfwGetTime();float dt=float(std::min(now-last,.05));last=now;if(key(GLFW_KEY_ESCAPE))glfwSetWindowShouldClose(w,1);camera.update(w, dt);
        const bool focused = glfwGetWindowAttrib(w, GLFW_FOCUSED) == GLFW_TRUE;
        vec3 direction(0.0f);
        if (focused) {
            direction = camera.forward() * float(key(GLFW_KEY_W) - key(GLFW_KEY_S))
                      + camera.right() * float(key(GLFW_KEY_D) - key(GLFW_KEY_A));
        }
        const bool moving = glm::dot(direction, direction) > 0.0001f;
        const bool sprint = focused && (key(GLFW_KEY_LEFT_SHIFT) || key(GLFW_KEY_RIGHT_SHIFT));
        if (moving) {
            direction = glm::normalize(direction);
            const float speed = sprint ? 6.0f : 3.0f;
            city.move(pos, direction * speed * dt);
            // Model forward axis is assumed to be +Z.
            const float targetYaw = std::atan2(direction.x, direction.z);
            const float deltaYaw = std::remainder(targetYaw - yaw, glm::radians(360.0f));
            yaw += deltaYaw * (1.0f - std::exp(-12.0f * dt));
        }

        const int clip = moving ? run : ((focused && key(GLFW_KEY_F3)) ? preview : -1);
        if (clip != previousClip) {
            clock = 0.0;
            previousClip = clip;
        } else if (clip >= 0) {
            clock += dt * (moving && sprint ? 2.0 : 1.0);
        }
        const aiAnimation* a = clip >= 0 ? model.scene->mAnimations[clip] : nullptr;
        model.pose(a,clock);int width,height;glfwGetFramebufferSize(w,&width,&height);if(height==0)continue;glViewport(0,0,width,height);glClearColor(.15f,.21f,.3f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glUseProgram(p);glUniform1i(glGetUniformLocation(p,"flipUV"),flipUV?1:0);mat4 vp=perspective(radians(55.f),float(width)/height,.1f,150.f)*camera.view(pos);auto draw=[&](Mesh& m,mat4 world){mat4 mvp=vp*world;glUniformMatrix4fv(glGetUniformLocation(p,"mvp"),1,GL_FALSE,value_ptr(mvp));glUniformMatrix4fv(glGetUniformLocation(p,"model"),1,GL_FALSE,value_ptr(world));glUniform4fv(glGetUniformLocation(p,"tint"),1,value_ptr(m.tint));glBindTexture(GL_TEXTURE_2D,m.tex);glBindVertexArray(m.vao);glDrawElements(GL_TRIANGLES,m.count,GL_UNSIGNED_INT,nullptr);};glUniform1i(glGetUniformLocation(p,"debugMode"),0);for(auto& batch:city.batches)if(batch.mesh.count>0)draw(batch.mesh,mat4(1));glUniform1i(glGetUniformLocation(p,"debugMode"),debugMode);mat4 world=translate(mat4(1),pos)*rotate(mat4(1),yaw,vec3(0,1,0))*scale(mat4(1),vec3(model.scale))*translate(mat4(1),-model.center);for(auto& m:model.meshes)draw(m,world);glfwSwapBuffers(w);}glfwTerminate();return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';glfwTerminate();return 1;}}
